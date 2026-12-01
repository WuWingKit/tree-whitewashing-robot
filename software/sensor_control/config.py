"""One explicit calibration file; example dimensions never count as calibration."""
from copy import deepcopy
import json
import math
from pathlib import Path

EXAMPLE = Path(__file__).with_name("config.example.json")


def load_config(path=None):
    cfg = json.loads(Path(path or EXAMPLE).read_text(encoding="utf-8-sig"))
    validate(cfg)
    return cfg


def _number(value, low, high, name):
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not math.isfinite(value) or not low <= value <= high:
        raise ValueError(f"{name}: expected finite number in [{low}, {high}]")


def validate(cfg):
    from urllib.parse import urlparse
    u = urlparse(cfg["robot_url"])
    if u.scheme != "http" or not u.hostname or u.username or u.password or u.path not in ("", "/") or u.query or u.fragment:
        raise ValueError("robot_url must be an HTTP origin without credentials or path")
    if cfg["camera_topology"] != "stm32-hub":
        raise ValueError("this workstation currently targets the single-stream STM32 Hub topology")
    ids = []
    for role in ("front", "work"):
        c = cfg["cameras"][role]
        _number(c["id"], 0, 1, "camera id");ids.append(c["id"])
        _number(c["format"], 0, 2, "Hub quality profile")
        if type(c["swap_rb"]) is not bool: raise ValueError("swap_rb must be boolean")
        if len(c["white_balance_bgr"])!=3: raise ValueError("BGR white balance triples required")
        for gain in c["white_balance_bgr"]: _number(gain,.1,4,"white balance gain")
        if len(c["roi"]) != 4: raise ValueError("roi is normalized x,y,width,height")
        x,y,w,h = c["roi"]
        for n,v in zip(("x","y","w","h"),(x,y,w,h)): _number(v, 0, 1, "roi " + n)
        if w <= 0 or h <= 0 or x+w > 1.000001 or y+h > 1.000001: raise ValueError("ROI outside image")
        _number(c["aim_x"], 0, 1, "aim_x")
    if len(set(ids)) != 2: raise ValueError("front and work must use different cameras")
    v=cfg["vision"]
    for low,high in v["foreground_hsv_ranges"] + [[v["white_hsv_low"],v["white_hsv_high"]]]:
        if len(low)!=3 or len(high)!=3: raise ValueError("HSV triples required")
        for i in range(3):
            _number(low[i],0,179 if i==0 else 255,"HSV low")
            _number(high[i],low[i],179 if i==0 else 255,"HSV high")
    if not v["foreground_hsv_ranges"]: raise ValueError("foreground HSV calibration required")
    for key in ("min_area_fraction","max_area_fraction","min_fill_fraction","coverage_needs_below","coverage_done_above","center_tolerance"):
        _number(v[key],0,1,key)
    if not v["min_area_fraction"]<v["max_area_fraction"] or not v["coverage_needs_below"]<v["coverage_done_above"]:
        raise ValueError("area and coverage bounds must be ordered")
    _number(v["min_aspect_ratio"],1,30,"aspect");_number(v["min_roi_pixels"],10,10000000,"ROI pixels")
    _number(v["confirmation_frames"],2,20,"confirmation_frames");_number(v["max_frame_age_ms"],50,1500,"frame age")
    _number(v["camera_switch_timeout_s"],1,15,"camera switch timeout")
    g=cfg["guard"]
    for key in ("target_min","target_max","front_min","rear_min"): _number(g[key],20,255,key)
    if not g["target_min"]<g["target_max"]: raise ValueError("target_min must be below target_max")
    _number(g["max_age_ms"],50,500,"ToF age");_number(g["spread_mm"],1,30,"spread")
    if g["target_sensor_to_nozzle_mm"] is not None:
        _number(g["target_sensor_to_nozzle_mm"],-200,200,"sensor/nozzle offset")
    a=cfg["alignment"]
    if len(a["matrix"])!=2 or any(len(row)!=2 for row in a["matrix"]): raise ValueError("alignment matrix must be 2x2")
    for row in a["matrix"]:
        for value in row: _number(value,-1000,1000,"alignment gain")
    _number(a["max_duty"],1,100,"max_duty");_number(a["seek_duty"],0,100,"seek_duty")
    _number(a["target_mm"],g["target_min"],g["target_max"],"alignment target")
    _number(a["distance_tolerance_mm"],1,15,"distance tolerance")
    for key in ("timeout_s","seek_timeout_s"): _number(a[key],1,120,key)
    m=cfg["motion"]
    for key in ("clamp_open_us","clamp_close_us"): _number(m[key],1400,1600,key)
    for key in ("clamp_settle_s","verify_delay_s"): _number(m[key],0.7,10,key)
    _number(m["operation_timeout_s"],1,54,"work timeout")
    _number(m["spray_direction"],0,1,"direction")
    if m["travel_steps"] is not None: _number(m["travel_steps"],1,10000,"travel_steps")
    for block in (v,g,a,m):
        if type(block["calibrated"]) is not bool: raise ValueError("calibrated must be boolean")
    if type(m["axis_reference_confirmed"]) is not bool: raise ValueError("axis reference confirmation must be boolean")
    if type(m["clamp_open_confirmed"]) is not bool: raise ValueError("initial open-clamp confirmation must be boolean")
    integer_values=[c["id"] for c in cfg["cameras"].values()]+[c["format"] for c in cfg["cameras"].values()]
    integer_values += [g[k] for k in ("target_min","target_max","front_min","rear_min","max_age_ms","spread_mm")]
    integer_values += [m["clamp_open_us"],m["clamp_close_us"],m["spray_direction"],v["confirmation_frames"]]
    if m["travel_steps"] is not None: integer_values.append(m["travel_steps"])
    if any(type(value) is not int for value in integer_values): raise ValueError("camera IDs, GPIO bounds, pulse widths and step counts must be integers")
    return cfg


def motion_errors(cfg):
    errors=[]
    for name in ("vision","guard","alignment","motion"):
        if cfg[name]["calibrated"] is not True: errors.append(name + " calibration missing")
    m=cfg["motion"];a=cfg["alignment"]
    if not m["axis_reference_confirmed"]: errors.append("axis starting reference not confirmed")
    if not m["clamp_open_confirmed"]: errors.append("initial open clamp not confirmed")
    if m["travel_steps"] is None: errors.append("travel steps not measured")
    if m["clamp_open_us"]==m["clamp_close_us"]: errors.append("clamp endpoints not measured")
    if not any(abs(v)>0 for row in a["matrix"] for v in row): errors.append("alignment response not measured")
    if cfg["guard"]["target_sensor_to_nozzle_mm"] is None: errors.append("sensor/nozzle offset not measured")
    return errors


def public_config(cfg):
    return deepcopy(cfg)
