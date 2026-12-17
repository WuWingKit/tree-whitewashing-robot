"""Compile and run the actual shared C on Windows using MSVC (or --cc gcc)."""
from pathlib import Path
import argparse
import os
import subprocess
from prepare import ROOT

def main():
    p=argparse.ArgumentParser();p.add_argument("--cc", default="msvc");p.add_argument("--suite",choices=["core","tof","ota","camera","spray","slide","wheel","brown","visual-center","camera-image","camera-access","tree-align","single-tree","mixer","wheel-reset","ota-feedback"],default="core");a=p.parse_args()
    out=ROOT/"stm32/build/tests";out.mkdir(parents=True,exist_ok=True)
    if a.suite == "tof":
        src=[ROOT/"tests/test_tof.c"]
    elif a.suite == "ota-feedback":
        src=[ROOT/"tests/test_ota_feedback.cpp"]
    elif a.suite == "wheel-reset":
        src=[ROOT/"tests/test_wheel_reset.c"]
    elif a.suite == "mixer":
        src=[ROOT/"tests/test_mixer.c",ROOT/"common/rc_control.c"]
    elif a.suite == "single-tree":
        src=[ROOT/"tests/test_single_tree.c",ROOT/"common/rc_spray_bench.c",ROOT/"common/rc_control.c"]
    elif a.suite == "tree-align":
        src=[ROOT/"tests/test_tree_align_preview.c"]
    elif a.suite == "camera-access":
        src=[ROOT/"tests/test_camera_access.c"]
    elif a.suite == "camera-image":
        src=[ROOT/"tests/test_camera_image.c",ROOT/"common/camera_image.c"]
    elif a.suite == "brown":
        src=[ROOT/"tests/test_brown_detection.c",ROOT/"common/brown_detection.c"]
    elif a.suite == "visual-center":
        src=[ROOT/"tests/test_visual_center.c",ROOT/"common/rc_visual_center.c"]
    elif a.suite == "spray":
        src = [ROOT/"tests/test_spray_bench.c", ROOT/"common/rc_spray_bench.c"]
    elif a.suite == "slide":
        src = [ROOT/"tests/test_slide_limits.c", ROOT/"common/rc_spray_bench.c"]
    elif a.suite == "wheel":
        src = [ROOT/"tests/test_wheel_pid.c", ROOT/"common/rc_wheel_pid.c"]
    elif a.suite == "camera":
        src = [ROOT/"tests/test_camera_link.c", ROOT/"common/camera_link.c"]
    else:
        src = [ROOT/("tests/test_core.c" if a.suite=="core" else "tests/test_ota_image.c"),
               ROOT/"common/rc_protocol.c",ROOT/"common/rc_control.c",ROOT/"common/rc_ota_image.c"]
    exe=out/("test_"+a.suite+(".exe" if os.name=="nt" else ""))
    env=os.environ.copy()
    if a.cc=="msvc":
        vswhere=Path(os.environ.get("ProgramFiles(x86)","C:/Program Files (x86)"))/"Microsoft Visual Studio/Installer/vswhere.exe"
        vs=Path(subprocess.check_output([str(vswhere),"-latest","-products","*","-property","installationPath"],text=True).strip())
        vcvars=vs/"VC/Auxiliary/Build/vcvars64.bat"
        settings=subprocess.check_output(f'chcp 65001 >nul && call "{vcvars}" >nul && set',
                                         shell=True,text=True,encoding='utf-8')
        for line in settings.splitlines():
            if '=' in line:
                key,value=line.split('=',1);env[key]=value
        compiler=next((vs/"VC/Tools/MSVC").glob("*/bin/Hostx64/x64/cl.exe"))
        cmd=[str(compiler),"/nologo","/W4","/WX",("/std:c++17" if a.suite=="ota-feedback" else "/std:c11"),("/TP" if a.suite=="ota-feedback" else "/TC"),"/I"+str(ROOT/"common")]+[str(s) for s in src]+["/Fe:"+str(exe)]
    else:
        cmd=[a.cc,"-std=c99","-Wall","-Wextra","-Werror","-I",str(ROOT/"common")]+[str(s) for s in src]+["-o",str(exe)]
    subprocess.run(cmd,cwd=out,env=env,check=True)
    subprocess.run([str(exe)],check=True)
if __name__=="__main__":main()
