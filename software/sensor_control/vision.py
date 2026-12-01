"""Configurable HSV/shape baseline for a controlled model scene, not a trained detector."""
from dataclasses import dataclass, asdict
import time
import cv2
import numpy as np


@dataclass(frozen=True)
class Observation:
    role: str
    frame_seq: int
    captured_at: float
    detected: bool=False
    center_error: float=0.0
    coverage: float | None=None
    classification: str="unknown"
    bbox: tuple | None=None
    shape_score: float=0.0
    reason: str="no trunk candidate"

    def json(self, now=None):
        d=asdict(self);d["age_ms"]=round(1000*((time.monotonic() if now is None else now)-self.captured_at))
        return d


class Vision:
    def __init__(self, cfg): self.cfg=cfg

    def correct(self,image,role):
        c=self.cfg["cameras"][role]
        if c["swap_rb"]: image=image[:,:,::-1].copy()
        return np.clip(image.astype(np.float32)*np.array(c["white_balance_bgr"],np.float32),0,255).astype(np.uint8)

    def analyze(self, image, role, seq, captured_at):
        v=self.cfg["vision"];c=self.cfg["cameras"][role]
        height,width=image.shape[:2]
        x,y,rw,rh=c["roi"];x0,y0=int(x*width),int(y*height)
        x1,y1=min(width,int((x+rw)*width)),min(height,int((y+rh)*height))
        crop=image[y0:y1,x0:x1];overlay=image.copy()
        if crop.size==0: return Observation(role,seq,captured_at,reason="empty ROI"),overlay
        hsv=cv2.cvtColor(crop,cv2.COLOR_BGR2HSV);mask=np.zeros(hsv.shape[:2],np.uint8)
        for low,high in v["foreground_hsv_ranges"]:
            mask=cv2.bitwise_or(mask,cv2.inRange(hsv,np.array(low,np.uint8),np.array(high,np.uint8)))
        kernel=np.ones((3,3),np.uint8)
        mask=cv2.morphologyEx(mask,cv2.MORPH_OPEN,kernel)
        mask=cv2.morphologyEx(mask,cv2.MORPH_CLOSE,kernel)
        contours,_=cv2.findContours(mask,cv2.RETR_EXTERNAL,cv2.CHAIN_APPROX_SIMPLE)
        candidates=[]
        for contour in contours:
            bx,by,bw,bh=cv2.boundingRect(contour);area=cv2.contourArea(contour)
            fraction=area/(crop.shape[0]*crop.shape[1]);fill=area/max(1,bw*bh)
            if v["min_area_fraction"]<=fraction<=v["max_area_fraction"] and bh/max(1,bw)>=v["min_aspect_ratio"] and fill>=v["min_fill_fraction"]:
                candidates.append((area,contour,(bx,by,bw,bh)))
        cv2.rectangle(overlay,(x0,y0),(x1-1,y1-1),(255,160,0),1)
        aim=int(c["aim_x"]*width);cv2.line(overlay,(aim,0),(aim,height-1),(255,160,0),1)
        if not candidates: return Observation(role,seq,captured_at),overlay
        candidates.sort(key=lambda item:item[0],reverse=True)
        # Ambiguous similarly sized candidates are not an automatic target.
        if len(candidates)>1 and candidates[1][0]>0.65*candidates[0][0]:
            return Observation(role,seq,captured_at,reason="multiple ambiguous trunks"),overlay
        area,contour,(bx,by,bw,bh)=candidates[0]
        trunk=np.zeros(mask.shape,np.uint8);cv2.drawContours(trunk,[contour],-1,255,-1)
        trunk=cv2.erode(trunk,np.ones((5,5),np.uint8))
        # Inspect the interior of the lower trunk, excluding borders and top/background.
        roi=np.zeros(mask.shape,np.uint8)
        roi[by+int(.2*bh):by+int(.9*bh),bx+int(.1*bw):bx+int(.9*bw)]=255
        valid=(trunk>0)&(roi>0)&(hsv[:,:,2]<250)&(hsv[:,:,2]>20)
        pixels=int(valid.sum());coverage=None;classification="unknown";reason="insufficient visible trunk pixels"
        if pixels>=v["min_roi_pixels"]:
            white=cv2.inRange(hsv,np.array(v["white_hsv_low"],np.uint8),np.array(v["white_hsv_high"],np.uint8))>0
            coverage=float((white&valid).sum()/pixels)
            classification="needs" if coverage<v["coverage_needs_below"] else "done" if coverage>=v["coverage_done_above"] else "unknown"
            reason="visible surface only; HSV controlled-scene baseline"
        bbox=(x0+bx,y0+by,bw,bh);error=(bbox[0]+bw/2)/width-c["aim_x"]
        obs=Observation(role,seq,captured_at,True,error,coverage,classification,bbox,min(1.,area/(bw*bh)),reason)
        cv2.rectangle(overlay,bbox[:2],(bbox[0]+bw,bbox[1]+bh),(20,200,20),2)
        cv2.putText(overlay,f"{classification} C={coverage if coverage is not None else -1:.2f} e={error:.3f}",
                    (8,22),cv2.FONT_HERSHEY_SIMPLEX,.5,(20,200,20),1)
        return obs,overlay
