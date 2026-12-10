"""Compile the actual embedded detector/encoder on Windows, then decode its JPEG."""
import json
import os
from pathlib import Path
import subprocess
import ctypes
import cv2
import numpy as np

ROOT=Path(__file__).resolve().parents[1]
out=ROOT.parents[1]/'output/marker-test/native-codec'
out.mkdir(parents=True,exist_ok=True)
stub=out/'esp_heap_caps.h'
stub.write_text('#pragma once\n#define CONFIG_SPIRAM 0\n#define CONFIG_SPIRAM_SUPPORT 0\n',encoding='utf-8')
vswhere=Path(os.environ['ProgramFiles(x86)'])/'Microsoft Visual Studio/Installer/vswhere.exe'
vs=Path(subprocess.check_output([str(vswhere),'-latest','-products','*','-property','installationPath'],text=True).strip())
vcvars=vs/'VC/Auxiliary/Build/vcvars64.bat'
env=os.environ.copy()
for line in subprocess.check_output(f'chcp 65001 >nul && call "{vcvars}" >nul && set',shell=True,text=True,encoding='utf-8').splitlines():
    if '=' in line:
        key,value=line.split('=',1);env[key]=value
compiler=next((vs/'VC/Tools/MSVC').glob('*/bin/Hostx64/x64/cl.exe'))
vendor=ROOT/'esp32/idf/main/third_party/jpge'
subprocess.run([str(compiler),'/nologo','/TC','/std:c11','/W4','/WX','/c','/I'+str(ROOT/'common'),
                str(ROOT/'common/brown_detection.c'),'/Fo:'+str(out/'brown.obj')],cwd=out,env=env,check=True)
subprocess.run([str(compiler),'/nologo','/TC','/std:c11','/W4','/WX','/c','/I'+str(ROOT/'common'),
                str(ROOT/'common/camera_image.c'),'/Fo:'+str(out/'camera_image.obj')],cwd=out,env=env,check=True)
subprocess.run([str(compiler),'/nologo','/std:c++17','/EHsc','/W3','/D_CRT_SECURE_NO_WARNINGS',
                '/I'+str(out),'/I'+str(ROOT/'common'),'/I'+str(vendor),str(ROOT/'tests/test_brown_jpeg.cpp'),
                str(vendor/'jpge.cpp'),str(out/'brown.obj'),str(out/'camera_image.obj'),'/Fe:'+str(out/'test_codec.exe')],cwd=out,env=env,check=True)
args=[str(out/'test_codec.exe'),str(out)]
reference=out.parent/'calibration/brown-reference-raw.jpg'
if reference.exists():
    raw_image=cv2.imdecode(np.frombuffer(reference.read_bytes(),np.uint8),cv2.IMREAD_COLOR)
    assert raw_image.shape==(120,160,3)
    (out/'camera-reference.rgb').write_bytes(cv2.cvtColor(raw_image,cv2.COLOR_BGR2RGB).tobytes())
    args.append(str(out/'camera-reference.rgb'))
subprocess.run(args,check=True)
image=cv2.imdecode(np.frombuffer((out/'brown-encoded.jpg').read_bytes(),np.uint8),cv2.IMREAD_COLOR)
assert image is not None and image.shape==(120,160,3)
green=(image[:,:,1]>170)&(image[:,:,0]<110)&(image[:,:,2]<110)
assert int(green.sum())>300
assert np.abs(image[0:8,0:30].astype(float)-25).mean()<5
report={'actual_embedded_c':'passed','actual_embedded_encoder':'passed','opencv_jpeg_decode':'passed',
        'output_shape':list(image.shape),'green_box_pixels':int(green.sum()),'rom_decoder':'not exercised by native test',
        'actual_camera_reference':'not provided','actual_hand_negative_frames':0,'hand_false_positives':[]}
if reference.exists():
    target=json.loads((out/'camera-reference-result.json').read_text(encoding='utf-8'))
    x,y,w,h=target['bbox'];displayed=[160-x-w,120-y-h,w,h]
    reference_box=[24,28,110,49]
    a,b,c,d=reference_box
    intersection=max(0,min(displayed[0]+w,a+c)-max(displayed[0],a))*max(0,min(displayed[1]+h,b+d)-max(displayed[1],b))
    iou=intersection/(w*h+c*d-intersection)
    assert iou>.85
    sample=cv2.imdecode(np.frombuffer((out/'camera-reference-encoded.jpg').read_bytes(),np.uint8),cv2.IMREAD_COLOR)
    cv2.imwrite(str(out/'camera-reference-display.jpg'),cv2.resize(cv2.rotate(sample[:,:,::-1],cv2.ROTATE_180),None,fx=4,fy=4,interpolation=cv2.INTER_NEAREST))
    report.update(actual_camera_reference='passed',displayed_bbox=displayed,reference_box_iou=round(iou,3))
negatives=sorted((out.parent/'hand-only').glob('*-raw.jpg'))
negatives+=sorted((out.parent/'hand-only-v0723').glob('*-raw.jpg'))
if negatives:
    library=out/'brown_detection_test.dll'
    subprocess.run([str(compiler),'/nologo','/LD',str(out/'brown.obj'),'/Fe:'+str(library),'/link','/EXPORT:brown_detect','/EXPORT:brown_draw'],cwd=out,env=env,check=True)
    class Box(ctypes.Structure):
        _fields_=[('x',ctypes.c_uint16),('y',ctypes.c_uint16),('w',ctypes.c_uint16),('h',ctypes.c_uint16),('pixels',ctypes.c_uint32),('centroid_x_q8',ctypes.c_uint32),('centroid_y_q8',ctypes.c_uint32),('boundary_support',ctypes.c_uint16),('clipped',ctypes.c_bool),('reliable',ctypes.c_bool),('incomplete',ctypes.c_uint8),('horizontal_support',ctypes.c_uint16),('horizontal_reliable',ctypes.c_bool),('clipped_horizontal',ctypes.c_bool),('clipped_vertical',ctypes.c_bool),('left_support',ctypes.c_uint16),('right_support',ctypes.c_uint16)]
    class Result(ctypes.Structure):
        _fields_=[('count',ctypes.c_uint),('boxes',Box*8),('ambiguous',ctypes.c_bool)]
    dll=ctypes.CDLL(str(library));detect=dll.brown_detect
    u8=ctypes.POINTER(ctypes.c_uint8)
    detect.argtypes=[u8,ctypes.c_uint,ctypes.c_uint,ctypes.c_bool,u8,u8,ctypes.POINTER(ctypes.c_uint32),ctypes.c_size_t,ctypes.POINTER(Result)]
    detect.restype=ctypes.c_bool
    failures=[]
    for path in negatives:
        bgr=cv2.imdecode(np.frombuffer(path.read_bytes(),np.uint8),cv2.IMREAD_COLOR)
        rgb=np.ascontiguousarray(cv2.cvtColor(bgr,cv2.COLOR_BGR2RGB));h,w=bgr.shape[:2];n=w*h
        mask=np.zeros(n,np.uint8);temporary=np.zeros(n,np.uint8);queue=np.zeros(n,np.uint32);result=Result()
        assert detect(rgb.ctypes.data_as(u8),w,h,True,mask.ctypes.data_as(u8),temporary.ctypes.data_as(u8),queue.ctypes.data_as(ctypes.POINTER(ctypes.c_uint32)),n,ctypes.byref(result))
        if result.count:failures.append({'image':str(path.relative_to(out.parent)),'candidates':result.count})
    report.update(actual_hand_negative_frames=len(negatives),hand_false_positives=failures)
    assert not failures,failures
    # Manually marked visible extents in the two saved shadow/hand observations.
    # These are actual image fixtures, never synthetic substitutes for a live test.
    shadow_boxes={'18826-raw.jpg':[34,36,104,54],'18834-raw.jpg':[34,36,104,54]}
    observations=[]
    draw=dll.brown_draw
    draw.argtypes=[u8,ctypes.c_uint,ctypes.c_uint,ctypes.POINTER(Result),u8]
    draw.restype=None
    for filename,expected in shadow_boxes.items():
        path=out.parent/'outline-reference'/filename
        if not path.exists():continue
        bgr=cv2.imdecode(np.frombuffer(path.read_bytes(),np.uint8),cv2.IMREAD_COLOR)
        rgb=np.ascontiguousarray(cv2.cvtColor(bgr,cv2.COLOR_BGR2RGB));h,w=bgr.shape[:2];n=w*h
        mask=np.zeros(n,np.uint8);temporary=np.zeros(n,np.uint8);queue=np.zeros(n,np.uint32);result=Result()
        assert detect(rgb.ctypes.data_as(u8),w,h,True,mask.ctypes.data_as(u8),temporary.ctypes.data_as(u8),queue.ctypes.data_as(ctypes.POINTER(ctypes.c_uint32)),n,ctypes.byref(result))
        assert result.count==1 and not result.ambiguous
        box=result.boxes[0];displayed=[w-box.x-box.w,h-box.y-box.h,box.w,box.h]
        x,y,bw,bh=displayed;a,b,c,d=expected
        intersection=max(0,min(x+bw,a+c)-max(x,a))*max(0,min(y+bh,b+d)-max(y,b))
        iou=intersection/(bw*bh+c*d-intersection)
        assert iou>.85
        # The hand overlaps the lower right and the bright top has missing color
        # evidence: retain only the observed region and mark its uncertainty.
        assert not box.reliable and box.incomplete & 64
        draw(rgb.ctypes.data_as(u8),w,h,ctypes.byref(result),mask.ctypes.data_as(u8))
        display=cv2.rotate(rgb,cv2.ROTATE_180) # raw RGB equals corrected display BGR
        cv2.imwrite(str(out/filename.replace('-raw.jpg','-outline.jpg')),cv2.resize(display,None,fx=4,fy=4,interpolation=cv2.INTER_NEAREST))
        cv2.imwrite(str(out/filename.replace('-raw.jpg','-mask.png')),cv2.rotate(mask.reshape(h,w)*255,cv2.ROTATE_180))
        observations.append({'file':filename,'bbox':displayed,'coarse_reference_bbox':expected,'reference_iou':round(iou,3),
                             'bbox_center':[x+bw/2,y+bh/2],'outline_reliable':bool(box.reliable),
                             'incomplete_flags':box.incomplete,'mask_pixels':box.pixels})
    if observations:
        centers=np.array([row['bbox_center'] for row in observations])
        report['shadow_and_hand_observations']=observations
        report['bbox_center_span_px']=np.ptp(centers,axis=0).tolist()
(out/'validation.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
print(json.dumps(report))
