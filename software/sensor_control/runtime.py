"""Observe by default. Three bounded workers isolate vision from control leases."""
from collections import deque
import json
from pathlib import Path
import threading
import time
import cv2
import numpy as np
from .config import load_config, validate, motion_errors, public_config
from .vision import Vision
from .workflow import Workflow
from .transport import RobotHTTP, ControlSession


class App:
    def __init__(self,config_path=None,output=None):
        self.config_path=Path(config_path) if config_path else None
        self.cfg=load_config(config_path)
        # A saved calibration is not evidence of the axis's current physical origin.
        self.cfg["motion"]["axis_reference_confirmed"]=False
        self.cfg["motion"]["clamp_open_confirmed"]=False
        self.http=RobotHTTP(self.cfg["robot_url"])
        self.control=ControlSession(self.http);self.vision=Vision(self.cfg);self.workflow=Workflow(self.cfg)
        self.lock=threading.RLock();self.stop_event=threading.Event();self.connected=False
        self.status={};self.status_at=0.;self.observations={};self.previews={};self.frames={}
        self.role="front";self.events=deque(maxlen=100);self.last_error="";self.threads=[]
        self.output=Path(output or Path(__file__).resolve().parents[2]/"output/sensor-control")/time.strftime("%Y%m%d-%H%M%S")
        self.output.mkdir(parents=True,exist_ok=True)
        (self.output/"config-used.json").write_text(json.dumps(self.cfg,ensure_ascii=False,indent=2),encoding="utf-8")
        self.log_lock=threading.Lock();self.event("startup","observe mode; no motion command sent")

    def event(self,kind,message,**extra):
        row={"time":time.time(),"kind":kind,"message":str(message),**extra}
        with self.log_lock:
            self.events.append(row)
            with (self.output/"events.jsonl").open("a",encoding="utf-8") as file:
                file.write(json.dumps(row,ensure_ascii=False)+"\n")

    def start_workers(self):
        for name,fn in (("status",self._poll),("camera",self._camera),("workflow",self._supervise)):
            worker=threading.Thread(target=fn,name=name,daemon=True);worker.start();self.threads.append(worker)

    def _poll(self):
        while not self.stop_event.wait(.1):
            if not self.connected: continue
            try:
                status=self.http.request("/api/status",timeout=.16)
                with self.lock:
                    self.status=status;self.status_at=time.monotonic()
                    if self.last_error.startswith("status: "): self.last_error=""
            except Exception as exc:
                with self.lock: self.last_error="status: "+str(exc)

    def _camera(self):
        selected=None;retry_at=0.;last_seq=None
        while not self.stop_event.wait(.06):
            if not self.connected: continue
            with self.lock: role=self.role;c=dict(self.cfg["cameras"][role]);vision=self.vision
            key=(role,c["id"],c["format"])
            try:
                if selected!=key:
                    if time.monotonic()<retry_at: continue
                    self.http.request("/api/camera/select",{"id":c["id"],"format":c["format"]},timeout=.2)
                    selected=key;last_seq=None
                    with self.lock: self.observations.pop(role,None)
                data,seq,captured_at=self.http.image(c["id"])
                if seq==last_seq: continue  # A cached JPEG never renews freshness or confirmation.
                last_seq=seq
                image=cv2.imdecode(np.frombuffer(data,np.uint8),cv2.IMREAD_COLOR)
                if image is None: raise ValueError("JPEG decode failed")
                # 0.6.4 keeps raw JPEG unchanged; match its fixed preview R/B correction.
                image=vision.correct(image,role)
                obs,overlay=vision.analyze(image,role,seq,captured_at)
                ok,jpeg=cv2.imencode(".jpg",overlay,[cv2.IMWRITE_JPEG_QUALITY,80])
                with self.lock:
                    if role!=self.role or vision is not self.vision: continue
                    self.observations[role]=obs;self.frames[role]=image.copy()
                    if self.last_error.startswith("camera: "): self.last_error=""
                    if ok: self.previews[role]=jpeg.tobytes()
                self.event("observation",role,**obs.json())
            except Exception as exc:
                with self.lock: self.last_error="camera: "+str(exc)
                if selected is None or time.monotonic()-retry_at>2:
                    selected=None;retry_at=time.monotonic()+1.

    def _apply(self,decision):
        self.role=decision.role
        self.control.desired(decision.left,decision.right,supervised=self.workflow.active,mixer=decision.mixer)
        for action in decision.actions:
            kind=action["kind"]
            self.event("action",kind,request=action)
            if kind=="stop": self.control.stop()
            elif kind=="clamp":
                reply=self.control.command("/api/clamp",{"pulse_us":int(action["pulse_us"]),"pwm_confirmed":1,"motion_calibrated":1})
                self.workflow.command_accepted(int(reply["report_seq"]))
            elif kind=="work":
                reply=self.control.command("/api/work",{"steps":int(action["steps"]),"direction":int(action["direction"]),
                                           "spray":action["spray"],"motion_calibrated":1,"clamp_confirmed":1})
                self.workflow.command_accepted(int(reply["report_seq"]))

    def _supervise(self):
        while not self.stop_event.wait(.04):
            try:
                with self.lock:
                    now=time.monotonic();old=self.workflow.state
                    if self.workflow.active:
                        if now-self.status_at>.25 or not self.control.token:
                            out=self.workflow.fail(now,"status or PC control lease lost")
                        else: out=self.workflow.tick(now,self.status,self.observations.get(self.role))
                        self._apply(out)
                    if old!=self.workflow.state:
                        if self.workflow.state=="FAULT":
                            self.cfg["motion"]["axis_reference_confirmed"]=False
                            self.cfg["motion"]["clamp_open_confirmed"]=False
                        self.event("transition",self.workflow.state,workflow=self.workflow.json())
            except Exception as exc:
                self.control.stop()
                with self.lock:
                    self.workflow.fail(time.monotonic(),str(exc));self.last_error=str(exc)
                    self.cfg["motion"]["axis_reference_confirmed"]=False
                    self.cfg["motion"]["clamp_open_confirmed"]=False
                self.event("fault",str(exc))

    def snapshot(self):
        with self.lock:
            now=time.monotonic()
            return {"connected":self.connected,"role":self.role,"robot":self.status,
                    "status_age_ms":round((now-self.status_at)*1000) if self.status_at else None,
                    "observations":{k:v.json(now) for k,v in self.observations.items()},
                    "workflow":self.workflow.json(),"pc_armed":bool(self.control.token),
                    "error":self.last_error or self.control.error,"calibration_errors":motion_errors(self.cfg),
                    "events":list(self.events)[-15:],"output":str(self.output)}

    def command(self,action,payload=None):
        payload=payload or {}
        if action=="stop":
            # STOP does not wait behind a vision/network worker's app lock.
            self.control.stop(force=True)
            with self.lock:
                if self.workflow.active:
                    self.cfg["motion"]["axis_reference_confirmed"]=False
                    self.cfg["motion"]["clamp_open_confirmed"]=False
                self.workflow.stop(time.monotonic())
            self.event("operator","stop and lock");return {"ok":True}
        with self.lock:
            if action=="connect": self.connected=True;return {"ok":True}
            if action=="select":
                if self.workflow.active: raise ValueError("camera owned by active cycle")
                if payload.get("role") not in ("front","work"): raise ValueError("unknown camera role")
                self.role=payload["role"];return {"ok":True}
            if action=="capture":
                if self.role not in self.frames: raise ValueError("no decoded image")
                path=self.output/f"{self.role}-{time.time_ns()}.jpg"
                ok,encoded=cv2.imencode(".jpg",self.frames[self.role])
                if not ok: raise ValueError("JPEG encode failed")
                path.write_bytes(encoded.tobytes());self.event("sample",str(path));return {"path":str(path)}
            if action=="save_config":
                if self.workflow.active or self.control.token: raise ValueError("stop and disarm before editing configuration")
                cfg=payload["config"];validate(cfg)
                # Rebind the HTTP origin only with no owner or active work.
                self.cfg=cfg;self.vision=Vision(cfg);self.workflow=Workflow(cfg)
                self.http=RobotHTTP(cfg["robot_url"]);self.control.http=self.http
                self.observations.clear();self.frames.clear();self.previews.clear()
                self.status={};self.status_at=0.
                destination=self.config_path or self.output/"config.local.json"
                destination.write_text(json.dumps(cfg,ensure_ascii=False,indent=2),encoding="utf-8")
                self.config_path=destination;self.event("config","saved",path=str(destination));return {"path":str(destination)}
            if time.monotonic()-self.status_at>.25: raise ValueError("fresh robot status required; connect first")
            if action=="configure_guard":
                if self.workflow.active or self.control.token: raise ValueError("stop and disarm first")
                g=self.cfg["guard"]
                if g["calibrated"] is not True: raise ValueError("measure ToF thresholds and mark guard calibration in the configuration")
                return self.http.request("/api/guard/configure",{k:int(v) for k,v in g.items() if k!="target_sensor_to_nozzle_mm"},timeout=.2)
            if action=="arm_limits":
                if self.workflow.active: raise ValueError("cycle already active")
                g=self.status.get("sensor_guard",{})
                if not g.get("enabled") or not g.get("drive_ok"): raise ValueError("configure guard and obtain three valid distances first")
                self.control.arm()
                # Give the matching STM32 status time to acknowledge ARM; a dedicated
                # finite poll below does not substitute a drive heartbeat.
                deadline=time.monotonic()+.6
                while time.monotonic()<deadline:
                    state=self.http.request("/api/status",timeout=.12)
                    if state.get("armed"):
                        self.status=state;self.status_at=time.monotonic();break
                    time.sleep(.02)
                else:
                    self.control.stop();raise ValueError("STM32 did not acknowledge ARM")
                return self.control.command("/api/actuator/test",{"mode":4,"value":0})
            if action=="start":
                if not self.control.token: raise ValueError("arm and physically check both limits first")
                self.workflow.start(time.monotonic(),self.status)
                self.control.desired(0,0,supervised=True);self.role="front"
                self.event("operator","start calibrated single-tree cycle");return {"ok":True}
            raise ValueError("unknown action")

    def config(self):
        with self.lock: return public_config(self.cfg)

    def close(self):
        self.control.close();self.stop_event.set()
        for thread in self.threads: thread.join(timeout=1)
