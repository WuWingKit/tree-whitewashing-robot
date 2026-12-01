"""Deterministic single-tree workflow. No I/O; the same state machine runs in replay."""
from dataclasses import dataclass, field
from .config import motion_errors


@dataclass
class Decision:
    role: str="front"
    left: int=0
    right: int=0
    mixer: int=0
    actions: list=field(default_factory=list)


class Workflow:
    ACTIVE={"SEARCH","ACQUIRE","ALIGN","CLOSE_WAIT","CLOSING","SPRAYING","VERIFY","RETURNING","OPENING"}

    def __init__(self,cfg):
        self.cfg=cfg;self.state="IDLE";self.reason="observe only";self.entered=0.
        self.role="front";self.count=0;self.last_frame=None;self.expected_seq=None
        self.confirm_label=None
        self.camera_seen=False
        self.quality="unknown";self.before=None;self.after=None;self.target_id=0

    @property
    def active(self): return self.state in self.ACTIVE

    def _state(self,state,now,reason=""):
        self.state=state;self.entered=now;self.reason=reason;self.count=0;self.last_frame=None;self.expected_seq=None;self.confirm_label=None;self.camera_seen=False

    def start(self,now,status):
        errors=motion_errors(self.cfg)
        g=status.get("sensor_guard",{});a=status.get("actuator_test",{})
        if errors: raise ValueError("; ".join(errors))
        if self.active: raise ValueError("cycle already active")
        if not status.get("online") or not status.get("armed") or status.get("estop") or status.get("maintenance"):
            raise ValueError("fresh armed session required")
        if not g.get("enabled") or not g.get("drive_ok") or not a.get("slide") or a.get("mode")!=0:
            raise ValueError("local sensor guard and checked limits required")
        if status.get("left") or status.get("right") or status.get("upper",{}).get("reported_mask"):
            raise ValueError("stop chassis and loads first")
        self.target_id+=1;self.role="front";self.quality="unknown";self.before=self.after=None
        self._state("SEARCH",now,"finding next trunk")

    def fail(self,now,reason):
        self._state("FAULT",now,reason)
        return Decision(self.role,actions=[{"kind":"stop"}])

    def stop(self,now):
        self._state("IDLE",now,"operator stop; re-arm required")
        return Decision(self.role,actions=[{"kind":"stop"}])

    def command_accepted(self,seq): self.expected_seq=seq

    def _new(self,obs):
        key=(obs.role,obs.frame_seq)
        if key==self.last_frame: return False
        self.last_frame=key;return True

    def _complete(self,status):
        if self.state in ("CLOSING","OPENING"):
            clamp=status.get("clamp",{})
            expected=self.cfg["motion"]["clamp_close_us" if self.state=="CLOSING" else "clamp_open_us"]
            return self.expected_seq is not None and clamp.get("available") and clamp.get("holding") and clamp.get("pulse_us")==expected and clamp.get("report_seq")==self.expected_seq
        a=status.get("actuator_test",{})
        return self.expected_seq is not None and a.get("available") and not a.get("pending") and a.get("report_seq")==self.expected_seq and a.get("mode")==0

    def tick(self,now,status,obs):
        out=Decision(self.role,mixer=1 if self.state in ("SEARCH","ACQUIRE","ALIGN") else 0)
        if not self.active: return out
        if not status.get("online") or not status.get("armed") or status.get("estop") or status.get("maintenance"):
            return self.fail(now,"controller offline, disarmed, stopped or maintaining")
        g=status.get("sensor_guard",{})
        if not g.get("available") or not g.get("enabled") or not g.get("drive_ok"):
            return self.fail(now,"local ToF guard not ready")
        camera_ready=obs is not None and obs.role==self.role and 0<=now-obs.captured_at<=self.cfg["vision"]["max_frame_age_ms"]/1000
        if not camera_ready:
            if self.state in ("SEARCH","ACQUIRE") and not self.camera_seen and now-self.entered<=self.cfg["vision"]["camera_switch_timeout_s"]:
                return Decision(self.role)
            return self.fail(now,"fresh selected-camera frame missing")
        self.camera_seen=True
        v=self.cfg["vision"];m=self.cfg["motion"];a=self.cfg["alignment"]
        if self.state=="SEARCH":
            if now-self.entered>a["seek_timeout_s"]: return self.fail(now,"search timeout")
            if not obs.detected:
                self.count=0;out.left=out.right=int(a["seek_duty"]);return out
            if self._new(obs): self.count+=1
            if self.count>=v["confirmation_frames"]:
                self.role="work";self._state("ACQUIRE",now,"switching to work camera; chassis commanded stopped")
                return Decision(self.role)
        elif self.state=="ACQUIRE":
            if now-self.entered>self.cfg["vision"]["camera_switch_timeout_s"]+5: return self.fail(now,"work target not confirmed")
            if obs.detected and obs.classification!="unknown":
                if obs.classification!=self.confirm_label:
                    self.confirm_label=obs.classification;self.count=0
                if self._new(obs): self.count+=1
                if self.count>=v["confirmation_frames"]:
                    if obs.classification=="done":
                        self._state("SKIPPED",now,"visible surface already white");out.actions=[{"kind":"stop"}]
                    else:
                        self.before=obs.coverage;self._state("ALIGN",now,"aligning trunk and measured surface distance")
            else: self.count=0
        elif self.state=="ALIGN":
            if now-self.entered>a["timeout_s"]: return self.fail(now,"alignment timeout")
            if not obs.detected: return self.fail(now,"work trunk lost during alignment")
            tof=status.get("tof",[])
            if len(tof)!=3 or not tof[0].get("valid") or tof[0].get("mm") is None:
                return self.fail(now,"target ToF invalid")
            e=obs.center_error;distance=tof[0]["mm"]-a["target_mm"]
            aligned=abs(e)<=v["center_tolerance"] and abs(distance)<=a["distance_tolerance_mm"] and g.get("spray_ok")
            if aligned and not status.get("left") and not status.get("right"):
                if self._new(obs): self.count+=1
                if self.count>=v["confirmation_frames"]:
                    self._state("CLOSE_WAIT",now,"stopping mixer before exclusive clamp movement")
                    out.mixer=0
            elif aligned: self.count=0
            else:
                self.count=0
                values=[row[0]*e+row[1]*distance for row in a["matrix"]]
                out.left,out.right=[int(max(-a["max_duty"],min(a["max_duty"],round(value)))) for value in values]
        elif self.state=="CLOSE_WAIT":
            if now-self.entered>3: return self.fail(now,"loads did not stop before clamp command")
            if not status.get("left") and not status.get("right") and status.get("upper",{}).get("reported_mask")==0:
                self._state("CLOSING",now,"closing with calibrated endpoint; no clamp-position sensor")
                out.actions=[{"kind":"clamp","pulse_us":m["clamp_close_us"]}]
        elif self.state=="CLOSING":
            if now-self.entered>5: return self.fail(now,"clamp command acknowledgement timeout")
            if self._complete(status) and now-self.entered>=m["clamp_settle_s"]:
                if not obs.detected or not g.get("spray_ok"): return self.fail(now,"pose not confirmed before spraying")
                self._state("SPRAYING",now,"local finite lift and pump sequence")
                out.actions=[{"kind":"work","steps":m["travel_steps"],"direction":m["spray_direction"],"spray":1}]
        elif self.state in ("SPRAYING","RETURNING"):
            if not g.get("spray_ok"): return self.fail(now,"working distance invalid or unstable")
            if now-self.entered>m["operation_timeout_s"]: return self.fail(now,"finite travel timeout")
            if self._complete(status):
                if self.state=="SPRAYING": self._state("VERIFY",now,"pump off; checking visible coverage")
                else:
                    self._state("OPENING",now,"opening calibrated clamp endpoint")
                    out.actions=[{"kind":"clamp","pulse_us":m["clamp_open_us"]}]
        elif self.state=="VERIFY":
            if now-self.entered<m["verify_delay_s"]: return out
            if obs.detected and self._new(obs):
                self.count+=1;self.after=obs.coverage;self.quality=obs.classification
                if self.count>=v["confirmation_frames"]:
                    self._state("RETURNING",now,"returning finite travel with pump off")
                    out.actions=[{"kind":"work","steps":m["travel_steps"],"direction":1-m["spray_direction"],"spray":0}]
            if now-self.entered>8: return self.fail(now,"visible coverage cannot be assessed")
        elif self.state=="OPENING":
            if now-self.entered>5: return self.fail(now,"open-clamp acknowledgement timeout")
            if self._complete(status) and now-self.entered>=m["clamp_settle_s"]:
                self._state("DONE" if self.quality=="done" else "REVIEW",now,
                            "single-tree cycle finished; visible coverage only; no automatic repeat spraying")
                out.actions=[{"kind":"stop"}]
        return out

    def json(self):
        return {"state":self.state,"reason":self.reason,"role":self.role,"active":self.active,
                "expected_seq":self.expected_seq,"target_id":self.target_id,"before":self.before,"after":self.after,"quality":self.quality}
