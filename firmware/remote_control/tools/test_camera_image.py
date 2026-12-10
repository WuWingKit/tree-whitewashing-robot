"""Offline validation of actual C display filter + JPGE; no device/network access.

Optional private fixtures: output/marker-test/{calibration,outline-reference}.
Missing photographs are reported as not provided, never as passed live tests.
"""
import ctypes as ct
import json
import os
from pathlib import Path
import subprocess
import time
import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont

ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT.parents[1]/'output/marker-test/image-cleanup'
OUT.mkdir(parents=True,exist_ok=True)
vswhere=Path(os.environ['ProgramFiles(x86)'])/'Microsoft Visual Studio/Installer/vswhere.exe'
vs=Path(subprocess.check_output([str(vswhere),'-latest','-products','*','-property','installationPath'],text=True).strip())
vcvars=vs/'VC/Auxiliary/Build/vcvars64.bat'
env=os.environ.copy()
for line in subprocess.check_output(f'chcp 65001 >nul && call "{vcvars}" >nul && set',shell=True,text=True,encoding='utf-8').splitlines():
    if '=' in line:
        key,value=line.split('=',1);env[key]=value
compiler=next((vs/'VC/Tools/MSVC').glob('*/bin/Hostx64/x64/cl.exe'))
vendor=ROOT/'esp32/idf/main/third_party/jpge'
(OUT/'esp_heap_caps.h').write_text('#pragma once\n#define CONFIG_SPIRAM 0\n#define CONFIG_SPIRAM_SUPPORT 0\n')
objects=[]
for name in ['camera_image','brown_detection']:
    obj=OUT/(name+'.obj');objects.append(str(obj))
    subprocess.run([str(compiler),'/nologo','/TC','/std:c11','/W4','/WX','/c',
                    '/I'+str(ROOT/'common'),str(ROOT/'common'/(name+'.c')),'/Fo:'+str(obj)],cwd=OUT,env=env,check=True)
library=OUT/'camera_image_test.dll'
subprocess.run([str(compiler),'/nologo','/LD','/std:c++17','/EHsc','/W3','/D_CRT_SECURE_NO_WARNINGS',
                '/I'+str(OUT),'/I'+str(vendor),str(ROOT/'tests/camera_image_codec.cpp'),str(vendor/'jpge.cpp'),
                *objects,'/Fe:'+str(library),'/link','/EXPORT:camera_test_encode',
                '/EXPORT:camera_image_prepare','/EXPORT:brown_detect','/EXPORT:brown_draw'],cwd=OUT,env=env,check=True)

class Stats(ct.Structure):
    _fields_=[('white_clip_permille',ct.c_uint16),('channel_clip_permille',ct.c_uint16),
              ('denoised_permille',ct.c_uint16),('highlight_permille',ct.c_uint16),('mean_level',ct.c_uint8)]
class Box(ct.Structure):
    _fields_=[('x',ct.c_uint16),('y',ct.c_uint16),('w',ct.c_uint16),('h',ct.c_uint16),
              ('pixels',ct.c_uint32),('centroid_x_q8',ct.c_uint32),('centroid_y_q8',ct.c_uint32),
              ('boundary_support',ct.c_uint16),('clipped',ct.c_bool),('reliable',ct.c_bool),
              ('incomplete',ct.c_uint8),('horizontal_support',ct.c_uint16),('horizontal_reliable',ct.c_bool),
              ('clipped_horizontal',ct.c_bool),('clipped_vertical',ct.c_bool),('left_support',ct.c_uint16),('right_support',ct.c_uint16)]
class Result(ct.Structure):
    _fields_=[('count',ct.c_uint),('boxes',Box*8),('ambiguous',ct.c_bool)]
dll=ct.CDLL(str(library));u8=ct.POINTER(ct.c_uint8)
dll.camera_image_prepare.argtypes=[u8,ct.c_uint,ct.c_uint,u8,ct.c_size_t,ct.POINTER(Stats)]
dll.camera_image_prepare.restype=ct.c_bool
dll.brown_detect.argtypes=[u8,ct.c_uint,ct.c_uint,ct.c_bool,u8,u8,ct.POINTER(ct.c_uint32),ct.c_size_t,ct.POINTER(Result)]
dll.brown_detect.restype=ct.c_bool
dll.brown_draw.argtypes=[u8,ct.c_uint,ct.c_uint,ct.POINTER(Result),u8]
dll.brown_draw.restype=None
dll.camera_test_encode.argtypes=[u8,ct.c_uint,ct.c_uint,ct.c_int,u8,ct.c_size_t]
dll.camera_test_encode.restype=ct.c_size_t
def ptr(a):return a.ctypes.data_as(u8)
def prepare(rgb):
    out=rgb.copy();h,w=rgb.shape[:2];scratch=np.zeros(rgb.size,np.uint8);stats=Stats()
    assert dll.camera_image_prepare(ptr(out),w,h,ptr(scratch),scratch.size,ct.byref(stats))
    return out,stats
def detect(rgb):
    h,w=rgb.shape[:2];mask=np.zeros((h,w),np.uint8);tmp=mask.copy();queue=np.zeros(h*w,np.uint32);result=Result()
    assert dll.brown_detect(ptr(rgb),w,h,True,ptr(mask),ptr(tmp),queue.ctypes.data_as(ct.POINTER(ct.c_uint32)),w*h,ct.byref(result))
    return result,mask
def encode(rgb,quality):
    h,w=rgb.shape[:2];buf=np.zeros(60*1024,np.uint8)
    length=dll.camera_test_encode(ptr(rgb),w,h,quality,ptr(buf),len(buf))
    assert 4<length<=len(buf)
    decoded=cv2.imdecode(buf[:length],cv2.IMREAD_COLOR)
    assert decoded is not None and decoded.shape==rgb.shape
    return buf[:length].tobytes(),cv2.cvtColor(decoded,cv2.COLOR_BGR2RGB)
def stats_dict(s):return {name:int(getattr(s,name)) for name,_ in s._fields_}

rng=np.random.default_rng(20261208)
clean=np.full((120,160,3),120,np.uint8)
noisy=np.clip(clean.astype(np.int16)+rng.integers(-10,11,clean.shape),0,255).astype(np.uint8)
filtered,_=prepare(noisy)
before=float(np.mean((noisy[2:-2,2:-2].astype(float)-120)**2))
after=float(np.mean((filtered[2:-2,2:-2].astype(float)-120)**2))
assert after<before*.65
# Step edges, already checked byte-for-byte in the public C unit test, also
# cross actual JPEG generation to catch accidental extra chroma subsampling.
edge=np.full((120,160,3),35,np.uint8);edge[:,80:]=175
edge_filtered,_=prepare(edge);assert np.array_equal(edge_filtered,edge)
_,edge_jpeg=encode(edge_filtered,90)
assert abs(float(edge_jpeg[:,79].mean())-35)<3 and abs(float(edge_jpeg[:,80].mean())-175)<3
all_white=np.full_like(clean,255);white_output,white_stats=prepare(all_white)
assert white_stats.white_clip_permille==1000 and np.all(white_output==239)
_,sample90=encode(noisy,90);_,sample85=encode(noisy,85)
mse90=float(np.mean((noisy.astype(float)-sample90)**2));mse85=float(np.mean((noisy.astype(float)-sample85)**2))
assert mse90<mse85

fixtures=OUT.parent
paths=[fixtures/'calibration/brown-reference-raw.jpg',
       fixtures/'outline-reference/18826-raw.jpg',fixtures/'outline-reference/18834-raw.jpg']
rows=[];panels=[]
for path in paths:
    if not path.exists():continue
    raw=cv2.imdecode(np.frombuffer(path.read_bytes(),np.uint8),cv2.IMREAD_COLOR)
    rgb=np.ascontiguousarray(cv2.cvtColor(raw,cv2.COLOR_BGR2RGB));h,w=rgb.shape[:2]
    result,mask=detect(rgb);assert result.count==1 and not result.ambiguous
    geometry=bytes(result)
    start=time.perf_counter();processed,measured=prepare(rgb);host_ms=(time.perf_counter()-start)*1000
    # Filter is display-only, consumes no detector structures; draw AFTER it.
    assert bytes(result)==geometry
    baseline=rgb.copy()
    dll.brown_draw(ptr(baseline),w,h,ct.byref(result),ptr(mask))
    dll.brown_draw(ptr(processed),w,h,ct.byref(result),ptr(mask))
    box=result.boxes[0]
    assert np.array_equal(processed[box.y,box.x],baseline[box.y,box.x])
    old_bytes,old_decoded=encode(baseline,85);new_bytes,new_decoded=encode(processed,90)
    (OUT/(path.stem+'-before.jpg')).write_bytes(old_bytes)
    (OUT/(path.stem+'-after.jpg')).write_bytes(new_bytes)
    # Raw camera RGB is displayed BGR after the existing console R/B swap.
    old_display=cv2.rotate(old_decoded,cv2.ROTATE_180)
    new_display=cv2.rotate(new_decoded,cv2.ROTATE_180)
    panels.append((old_display,new_display))
    rows.append({'fixture':str(path.relative_to(fixtures)),'source_size':[w,h],
                 'measurements':stats_dict(measured),'baseline_jpeg_bytes':len(old_bytes),
                 'processed_jpeg_bytes':len(new_bytes),'displayed_bbox':[w-box.x-box.w,h-box.y-box.h,box.w,box.h],
                 'detection_unchanged_by_display_processing':True,'host_filter_ms':round(host_ms,3)})

# Real hand negatives still use original pixels, as the firmware does.
negatives=sorted((fixtures/'hand-only').glob('*-raw.jpg'))+sorted((fixtures/'hand-only-v0723').glob('*-raw.jpg'))
false=[]
for path in negatives:
    bgr=cv2.imdecode(np.frombuffer(path.read_bytes(),np.uint8),cv2.IMREAD_COLOR)
    hand_rgb=np.ascontiguousarray(cv2.cvtColor(bgr,cv2.COLOR_BGR2RGB))
    result,_=detect(hand_rgb)
    if result.count:false.append(path.name)
    # The new path also outputs display-processed video with NO target.
    hand_display,_=prepare(hand_rgb)
    encode(hand_display,90)
assert not false
report={'profile':'edge-denoise-highlight-v1','offline_only':True,'hardware_tested':False,
        'synthetic_flat_noise_mse_before':round(before,3),'synthetic_flat_noise_mse_after':round(after,3),
        'synthetic_flat_noise_mse_reduction_percent':round(100*(1-after/before),1),
        'step_edge_preserved':True,'jpeg90_mse':round(mse90,3),'jpeg85_mse':round(mse85,3),
        'source_clipping_not_hidden_by_tone_mapping':True,'real_fixtures':rows,
        'real_fixture_status':'passed' if rows else 'not provided',
        'hand_negative_count':len(negatives),'hand_false_positives':false,
        'hand_negative_status':'passed' if negatives else 'not provided',
        'sensor_exposure_control':False,'esp32_processing_latency':'not measured offline',
        'clipped_detail_restored':False}
(OUT/'validation.json').write_text(json.dumps(report,indent=2,ensure_ascii=False),encoding='utf-8')
if panels:
    # Identical enlargement on both sides; no invented resolution/detail.
    font=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',22)
    small=ImageFont.truetype('C:/Windows/Fonts/msyh.ttc',17)
    canvas=Image.new('RGB',(1320,82+len(panels)*520+60),'#15202a');draw=ImageDraw.Draw(canvas)
    draw.text((20,12),'离线留样对比：同一原始帧、同一识别结果、相同倍数放大',font=font,fill='white')
    draw.text((20,48),'原流程：JPEG 85',font=small,fill='#cbd8e2')
    draw.text((680,48),'改进：保边降噪 + 亮部压缩 + JPEG 90',font=small,fill='#a8e8ce')
    for i,(old,new) in enumerate(panels):
        for j,display in enumerate([old,new]):
            enlarged=cv2.resize(display,(640,480),interpolation=cv2.INTER_NEAREST)
            canvas.paste(Image.fromarray(cv2.cvtColor(enlarged,cv2.COLOR_BGR2RGB)),(20+660*j,82+520*i))
        draw.text((20,82+520*i+484),rows[i]['fixture'],font=small,fill='#cbd8e2')
    draw.text((20,82+len(panels)*520),'160×120 原图；纯白处没有恢复出新细节。此图不是断电后的实拍。',font=small,fill='#f4d293')
    canvas.save(OUT/'comparison.png')
    canvas.crop((0,0,1320,610)).save(OUT/'comparison-one.png')
print(json.dumps(report,ensure_ascii=True))
