"""Prepare the checked-in Keil project and optionally the ESP32 sketch.

Python 3 with zopfli. Run npm ci --prefix tools/web_min --ignore-scripts before ESP32 builds.
"""
from pathlib import Path
import argparse
import subprocess
import shutil
import json
import secrets
import re
import zipfile
import hashlib
import io
import gzip
from urllib.request import urlopen
import xml.etree.ElementTree as ET

def web_gzip(content):
    # Same gzip wire format and original bytes; only the build-time encoding
    # changes. The current all-feature image needs the smaller representation.
    from zopfli.gzip import compress
    return compress(content, numiterations=40)

def jsmin(source):
    # Keep global bindings and public property names shared across page scripts.
    # Use the pinned local binary only. Never fetch dependencies while building.
    terser = ROOT / "tools/web_min/node_modules/terser/bin/terser"
    if not terser.exists() or not shutil.which("node"):
        raise SystemExit("Install Node.js and run npm ci --prefix firmware/remote_control/tools/web_min --ignore-scripts from the repository root")
    return subprocess.run(["node", str(terser), "--mangle", "--compress"],
                          input=source, stdout=subprocess.PIPE, text=True, encoding="utf-8",
                          check=True).stdout.strip()

def web_content(content, suffix):
    if suffix == '.js':
        return jsmin(content.decode('utf-8')).encode('utf-8')
    if suffix == '.html':
        text = content.decode('utf-8')
        return re.sub(r'(<script>)([\s\S]*?)(</script>)',
                      lambda m: m[1]+jsmin(m[2])+m[3], text).encode('utf-8')
    return content

ROOT = Path(__file__).resolve().parents[1]
HAL_NAMES = ["stm32f4xx_hal", "stm32f4xx_hal_cortex", "stm32f4xx_hal_gpio",
             "stm32f4xx_hal_rcc", "stm32f4xx_hal_rcc_ex", "stm32f4xx_hal_flash",
             "stm32f4xx_hal_flash_ex", "stm32f4xx_hal_pwr", "stm32f4xx_hal_pwr_ex",
             "stm32f4xx_hal_dma", "stm32f4xx_hal_tim", "stm32f4xx_hal_tim_ex",
             "stm32f4xx_hal_uart", "stm32f4xx_hal_iwdg"]
CAMERA_HAL = ["stm32f4xx_hal_hcd", "stm32f4xx_ll_usb", "stm32f4xx_hal_spi"]
USB_HOST_CORE = ["usbh_core", "usbh_ctlreq", "usbh_ioreq", "usbh_pipes"]
USB_HOST_URL = "https://codeload.github.com/STMicroelectronics/stm32-mw-usb-host/zip/refs/tags/v3.5.1"
USB_HOST_SHA256 = "84ff5f6529a9d93e374587c9bed09c39aebe6d99231c58459af29fae83059838"

def enable_full_speed_isoc(host):
    path = host / "Core/Src/usbh_ctlreq.c"
    source = path.read_text(encoding="utf-8")
    pattern = (r"(/\* For full-speed isochronous endpoints,[^\n]+\n"
               r"[^\n]+\n[^\n]+\n[^\n]+\n[^\n]+\n"
               r"\s*\(ep_descriptor->wMaxPacketSize > )(64|1023)U")
    updated, matches = re.subn(pattern, r"\g<1>1023U", source)
    if matches != 1:
        raise SystemExit("Unexpected ST full-speed isochronous endpoint validation")
    if updated != source:
        path.write_text(updated, encoding="utf-8")

def prepare_usb_host(vendor, archive=None):
    target = vendor / "usb-host"
    if archive is None and (target / ".archive-sha256").is_file():
        if (target / ".archive-sha256").read_text(encoding="ascii") == USB_HOST_SHA256:
            enable_full_speed_isoc(target)
            return target
    if archive is None:
        with urlopen(USB_HOST_URL, timeout=35) as response:
            archive = response.read(8 * 1024 * 1024)
    else:
        archive = Path(archive).read_bytes()
    if hashlib.sha256(archive).hexdigest() != USB_HOST_SHA256:
        raise SystemExit("ST USB Host v3.5.1 archive checksum mismatch")
    with zipfile.ZipFile(io.BytesIO(archive)) as z:
        for name in z.namelist():
            rel = name.split("/", 1)[-1]
            if not name.endswith("/") and (rel.startswith(("Core/Inc/", "Core/Src/")) or rel == "LICENSE.md"):
                path = target / rel
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(z.read(name))
    enable_full_speed_isoc(target)
    (target / ".archive-sha256").write_text(USB_HOST_SHA256, encoding="ascii")
    return target

def prepare(materials, usb_host_archive=None):
    candidates = list(materials.rglob("3，标准例程-HAL库版本.zip"))
    if len(candidates) != 1:
        raise SystemExit("Expected one ALIENTEK HAL examples ZIP; use --materials to specify the directory.")
    vendor = ROOT / "stm32/.vendor"
    vendor.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(candidates[0]) as z:
        base = next(n.rsplit("USER/Template.uvprojx", 1)[0] for n in z.namelist()
                    if "0-1 Template" in n and n.endswith("USER/Template.uvprojx"))
        for n in z.namelist():
            if not n.startswith(base) or n.endswith("/"):
                continue
            rel = n[len(base):]
            allowed = (rel.startswith("CORE/") or
                       rel.startswith("HALLIB/STM32F4xx_HAL_Driver/Inc/") or
                       rel in ["USER/stm32f4xx.h", "USER/stm32f407xx.h",
                               "USER/system_stm32f4xx.h", "USER/system_stm32f4xx.c"] or
                       rel in ["HALLIB/STM32F4xx_HAL_Driver/Src/"+s+".c" for s in HAL_NAMES+CAMERA_HAL])
            if allowed:
                target = vendor / rel
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(z.read(n))
        tree = ET.fromstring(z.read(base+"USER/Template.uvprojx"))
    target = tree.find(".//Target")
    target.find("TargetName").text = "RemoteControl"
    common = target.find("TargetOption/TargetCommonOption")
    common.find("OutputDirectory").text = ".\\build\\"
    common.find("ListingPath").text = ".\\build\\"
    common.find("OutputName").text = "remote_control"
    common.find("BrowseInformation").text = "0"
    common.find("Cpu").text = 'IRAM(0x20000000,0x20000) IROM(0x08000000,0x100000) CPUTYPE("Cortex-M4") FPU2 CLOCK(8000000) ELITTLE'
    opts = target.find("TargetOption/TargetArmAds/Cads")
    opts.find("uC99").text = "1"
    inc = ["App", "..\\common", ".vendor\\CORE", ".vendor\\USER",
           ".vendor\\HALLIB\\STM32F4xx_HAL_Driver\\Inc"]
    opts.find("VariousControls/IncludePath").text = ";".join(inc)
    opts.find("VariousControls/Define").text = "USE_HAL_DRIVER,STM32F407xx"
    groups = target.find("Groups")
    groups.clear()
    source_groups = {
        "Application": ["App/main.c", "App/tof.c", "../common/rc_protocol.c", "../common/rc_control.c", "../common/rc_spray_bench.c", "../common/rc_wheel_pid.c", "App/wheel_encoder.c"],
        "ST CMSIS": [".vendor/CORE/startup_stm32f407xx.s", ".vendor/USER/system_stm32f4xx.c"],
        "ST HAL": [".vendor/HALLIB/STM32F4xx_HAL_Driver/Src/"+s+".c" for s in HAL_NAMES],
    }
    for name, sources in source_groups.items():
        group = ET.SubElement(groups, "Group")
        ET.SubElement(group, "GroupName").text = name
        files = ET.SubElement(group, "Files")
        for source in sources:
            f = ET.SubElement(files, "File")
            ET.SubElement(f, "FileName").text = Path(source).name
            ET.SubElement(f, "FileType").text = "2" if source.endswith(".s") else "1"
            ET.SubElement(f, "FilePath").text = source.replace("/", "\\")
    configure_profile_targets(tree)
    prepare_usb_host(vendor, usb_host_archive)
    configure_camera_target(tree)
    ET.indent(tree)
    ET.ElementTree(tree).write(ROOT/"stm32/RemoteControl.uvprojx", encoding="utf-8", xml_declaration=True)
    prepare_sketch()
    print("Prepared ST HAL/CMSIS, Keil project and Arduino sketch. Originals unchanged.")

def configure_camera_target(tree):
    pcb2 = next(t for t in tree.findall(".//Target") if t.findtext("TargetName") == "RemoteControl_PCB_V2")
    config = pcb2.find("TargetOption/TargetArmAds/Cads/VariousControls")
    config.find("Define").text += ",TREE_F407_UVC=1"
    config.find("IncludePath").text += ";.vendor\\usb-host\\Core\\Inc"
    group = ET.SubElement(pcb2.find("Groups"), "Group")
    ET.SubElement(group, "GroupName").text = "USB Camera and SPI"
    files = ET.SubElement(group, "Files")
    sources = ["App/camera_f407.c", "App/camera_usb_ll.c", "../common/camera_link.c"]
    sources += [".vendor/usb-host/Core/Src/"+s+".c" for s in USB_HOST_CORE]
    sources += [".vendor/HALLIB/STM32F4xx_HAL_Driver/Src/"+s+".c" for s in CAMERA_HAL]
    for source in sources:
        node = ET.SubElement(files, "File")
        ET.SubElement(node, "FileName").text = Path(source).name
        ET.SubElement(node, "FileType").text = "1"
        ET.SubElement(node, "FilePath").text = source.replace("/", "\\")

def configure_profile_targets(tree):
    import copy
    targets=tree.find('.//Targets')
    base=next(t for t in targets if t.findtext('TargetName')=='RemoteControl')
    define=base.find('TargetOption/TargetArmAds/Cads/VariousControls/Define')
    original=[s for s in (define.text or '').split(',')if not s.startswith('ROBOT_WIRING_PROFILE=')]
    define.text=','.join(original+['ROBOT_WIRING_PROFILE=0'])
    pcb=next((t for t in targets if t.findtext('TargetName')=='RemoteControl_PCB_V1'),None)
    if pcb is None:
        pcb=copy.deepcopy(base);targets.append(pcb)
    pcb.find('TargetName').text='RemoteControl_PCB_V1'
    pcb.find('TargetOption/TargetArmAds/Cads/VariousControls/Define').text=','.join(original+['ROBOT_WIRING_PROFILE=1'])
    common=pcb.find('TargetOption/TargetCommonOption')
    common.find('OutputDirectory').text='.\\build\\pcb_v1\\'
    common.find('ListingPath').text='.\\build\\pcb_v1\\'
    pcb2=next((t for t in targets if t.findtext('TargetName')=='RemoteControl_PCB_V2'),None)
    if pcb2 is None:
        pcb2=copy.deepcopy(base);targets.append(pcb2)
    pcb2.find('TargetName').text='RemoteControl_PCB_V2'
    pcb2.find('TargetOption/TargetArmAds/Cads/VariousControls/Define').text=','.join(original+['ROBOT_WIRING_PROFILE=2'])
    common=pcb2.find('TargetOption/TargetCommonOption')
    common.find('OutputDirectory').text='.\\build\\pcb_v2\\'
    common.find('ListingPath').text='.\\build\\pcb_v2\\'


def prepare_sketch():
    sketch = ROOT/"esp32/RemoteControl"
    (sketch/"src").mkdir(exist_ok=True)
    for name in ["rc_protocol.c", "rc_protocol.h", "rc_ota_image.c", "rc_ota_image.h",
                 "rc_camera_access.h", "rc_tree_align_preview.h"]:
        shutil.copy2(ROOT/"common"/name, sketch/"src"/name)
    declarations = ["#pragma once", "#include <pgmspace.h>"]
    for symbol, asset in {"WEB_UI": "index.html", "CAMERA_PREVIEW_JS": "camera-preview.js",
                          "VISION_PREVIEW_JS": "vision-preview.js"}.items():
        packed = web_gzip(web_content((sketch/asset).read_bytes(),Path(asset).suffix))
        declarations.append(f'static const uint8_t {symbol}[] PROGMEM={{'+','.join(str(v) for v in packed)+'};')
    (sketch/"web_ui.h").write_text("\n".join(declarations)+"\n", encoding="utf-8")
    packed = web_gzip(web_content((sketch/"ota.html").read_bytes(),'.html'))
    (sketch/"ota_ui.h").write_text('#pragma once\n#include <pgmspace.h>\nstatic const uint8_t OTA_UI[] PROGMEM={'+','.join(map(str,packed))+'};\n',encoding="utf-8")
    bench = ROOT.parents[1] / "software/spray_bench"
    declarations = ["#pragma once", "#include <pgmspace.h>"]
    for symbol, asset in {"BENCH_CSS": bench/"bench.css", "WHEEL_STATUS_JS": bench/"wheel_status.js",
                          "BENCH_HTML": bench / "index.html", "BENCH_JS": bench / "bench.js",
                          "FIELD_HTML": bench / "field.html", "FIELD_CSS": bench / "field.css", "FIELD_JS": bench / "field.js", "LIMITS_HTML": bench / "limits.html", "LIMITS_JS": bench / "limits.js",
                          "FILM_JS": bench / "film.js", "SINGLE_TREE_HTML": bench / "single.html", "TREE_ALIGN_HTML": bench.parent / "tree_align/index.html"}.items():
        content = asset.read_bytes()
        if symbol in ("BENCH_HTML", "LIMITS_HTML"):
            content = content.replace(b'<html lang="zh-CN">', b'<html lang="zh-CN" data-vehicle="true">', 1)
        packed = web_gzip(web_content(content,asset.suffix))
        declarations.append(f'static const uint8_t {symbol}[] PROGMEM={{'+','.join(str(v) for v in packed)+'};')
    (sketch / "bench_ui.h").write_text("\n".join(declarations) + "\n", encoding="utf-8")
    credentials=ROOT/"esp32/ota_access.json"
    if not credentials.exists():
        credentials.write_text(json.dumps({"username":"admin","password":secrets.token_urlsafe(24)},indent=2),encoding="utf-8")
    access=json.loads(credentials.read_text(encoding="utf-8"))
    assert access["username"]=="admin" and re.fullmatch(r"[A-Za-z0-9_-]{16,80}",access["password"])
    (sketch/"ota_config.h").write_text('#pragma once\n#define OTA_USERNAME "admin"\n#define OTA_PASSWORD "'+access["password"]+'"\n',encoding="utf-8")

if __name__ == "__main__":
    p = argparse.ArgumentParser()
    mode = p.add_mutually_exclusive_group()
    mode.add_argument("--keil-only", action="store_true", help="prepare the checked-in Keil project without generating ESP32 files")
    mode.add_argument("--materials", type=Path, help="regenerate from a local ALIENTEK materials directory")
    p.add_argument("--usb-host-archive", type=Path, help="offline copy of the pinned ST USB Host v3.5.1 ZIP")
    args = p.parse_args()
    if args.materials is not None:
        prepare(args.materials, args.usb_host_archive)
    else:
        prepare_usb_host(ROOT/"stm32/.vendor", args.usb_host_archive)
        print("Keil project ready: stm32/RemoteControl.uvprojx (V4.2 target: RemoteControl_PCB_V2)")
        if not args.keil_only:
            prepare_sketch()
