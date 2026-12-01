"""Synthetic end-to-end demo: actual HSV detector + workflow, no robot transport."""
import argparse
from copy import deepcopy
import json
from pathlib import Path
import cv2
import numpy as np
from .config import load_config
from .vision import Vision
from .workflow import Workflow


def fixture_config():
    cfg=load_config()
    for name in ("vision","guard","alignment","motion"): cfg[name]["calibrated"]=True
    cfg["guard"]["target_sensor_to_nozzle_mm"]=10
    cfg["alignment"]["matrix"]=[[-100,2],[100,-2]]
    cfg["motion"].update(axis_reference_confirmed=True,clamp_open_confirmed=True,clamp_open_us=1400,clamp_close_us=1600,travel_steps=400)
    return cfg


def fixture_status():
    return {"online":True,"armed":True,"estop":False,"maintenance":False,"left":0,"right":0,
            "sensor_guard":{"available":True,"configured":True,"enabled":True,"drive_ok":True,"spray_ok":True,"reason":0},
            "upper":{"available":True,"reported_mask":0},
            "clamp":{"available":True,"holding":False,"pulse_us":0,"report_seq":0},
            "actuator_test":{"available":True,"pending":False,"slide":True,"mode":0,"report_seq":0},
            "tof":[{"id":i,"valid":True,"mm":40 if i==0 else 70,"status":0,"age_ms":10} for i in range(3)]}


def fixture_image(white=False,center=160):
    image=np.full((240,320,3),(100,125,20),np.uint8)
    cv2.rectangle(image,(center-22,20),(center+22,225),(45,90,145),-1)
    if white: cv2.rectangle(image,(center-22,20),(center+22,225),(215,215,215),-1)
    return image


def replay(output=None,inject_fault=False,already_white=False):
    cfg=fixture_config();machine=Workflow(cfg);vision=Vision(cfg);status=fixture_status()
    machine.start(0.,status);events=[];scheduled=None;painted=already_white;seq=0;last_state=None
    overlays={}
    for tick in range(200):
        now=tick/10.
        if scheduled and now>=scheduled[0]:
            _,sprayed=scheduled;status["actuator_test"]["mode"]=0;status["upper"]["reported_mask"]=0
            if sprayed: painted=True
            scheduled=None
        image=fixture_image(painted if machine.role=="work" else False)
        obs,overlay=vision.analyze(image,machine.role,tick,now)
        overlays["work_after" if painted and machine.role=="work" else machine.role]=overlay
        if inject_fault and machine.state=="SPRAYING": status["sensor_guard"]["drive_ok"]=False
        out=machine.tick(now,status,obs)
        if not scheduled: status["upper"]["reported_mask"]=out.mixer
        if machine.state!=last_state:
            events.append({"t":now,"state":machine.state,"reason":machine.reason});last_state=machine.state
        for action in out.actions:
            seq+=1
            if action["kind"]=="stop": status["armed"]=False
            elif action["kind"]=="clamp":
                status["clamp"].update(holding=True,pulse_us=action["pulse_us"],report_seq=seq)
                machine.command_accepted(seq)
            else:
                mode=5+action["direction"]+2*action["spray"]
                sprayed=action.get("spray",0)==1
                duration=action["steps"]/200
                status["actuator_test"].update(mode=mode,report_seq=seq,pending=False)
                status["upper"]["reported_mask"]=3 if sprayed else 0
                machine.command_accepted(seq);scheduled=(now+duration,sprayed)
        if not machine.active: break
    result={"source":"synthetic simulation; not hardware evidence","result":machine.json(),"events":events}
    if output:
        destination=Path(output);destination.mkdir(parents=True,exist_ok=True)
        (destination/"replay.json").write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding="utf-8")
        for name,overlay in overlays.items():
            ok,data=cv2.imencode(".jpg",overlay)
            if ok: (destination/(name+".jpg")).write_bytes(data.tobytes())
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("--output",type=Path)
    p.add_argument("--fault",action="store_true");p.add_argument("--already-white",action="store_true");args=p.parse_args()
    result=replay(args.output,args.fault,args.already_white)
    print(json.dumps(result,ensure_ascii=False,indent=2))
    expected="FAULT" if args.fault else "SKIPPED" if args.already_white else "DONE"
    if result["result"]["state"]!=expected: raise SystemExit("Replay did not finish as expected")


if __name__=="__main__": main()
