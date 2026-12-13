"""Resolve 0.7.46 ESP32-S3 watchdog telemetry locally with the matching build."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('report', help='diagnostics or state JSON, or - for stdin')
    parser.add_argument('--build', type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument('--addr2line', default=shutil.which('xtensa-esp32s3-elf-addr2line') or
        'E:/espwork/tree_robot_v3/tools/xtensa-esp-elf/esp-14.2.0_20241119/xtensa-esp-elf/bin/xtensa-esp32s3-elf-addr2line.exe')
    args = parser.parse_args()
    data = json.loads(sys.stdin.read() if args.report == '-' else Path(args.report).read_text(encoding='utf-8-sig'))
    data = data.get('telemetry',data)
    meta = json.loads((args.build/'ota.json').read_text(encoding='utf-8'))
    elf = args.build/'tree_robot_remote_control.elf'
    image = (args.build/'app.bin').read_bytes()
    if data.get('firmware') != meta['version'] or hashlib.sha256(image).hexdigest()!=meta['sha256']:
        raise SystemExit('Firmware or manifest mismatch')
    # ESP-IDF esp_app_desc_t.app_elf_sha256 at offset 144 in the first app segment.
    if hashlib.sha256(elf.read_bytes()).digest()!=image[176:208]:
        raise SystemExit('ELF does not match app.bin')
    diag = data.get('control_diag') or {}
    if diag.get('previous_valid') is not True:
        raise SystemExit('No retained trace from the previous boot')
    print('reset',data.get('reset_reason'),'stage',diag.get('previous_stage'),'cpu',diag.get('cpu'))
    pcs = [diag.get('pc'),*diag.get('backtrace',[])[:10]]
    addresses = list(dict.fromkeys(hex(x) for x in pcs if type(x) is int and 0<x<=0xffffffff))
    if not addresses:
        raise SystemExit('Stage only. No instruction address retained')
    subprocess.run([args.addr2line,'-a','-f','-C','-i','-e',str(elf),*addresses],check=True)

if __name__ == '__main__':
    main()
