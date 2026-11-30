"""ALIENTEK F407 USB-UART: backup, program, verify and explicitly start Flash.

Requires pyserial and stm32loader==1.0.0. Never changes protection/option bytes.
Use the board's USB_TTL port, not the ESP32 port or STM32 OTG camera connector.
"""
import argparse
from datetime import datetime
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def main():
    from stm32loader.uart import SerialConnection
    from stm32loader.bootloader import Stm32Bootloader

    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--port', required=True)
    p.add_argument('--profile', choices=['legacy', 'pcb_v1', 'pcb_v2'], required=True)
    p.add_argument('--baud', type=int, default=57600)
    p.add_argument('--backup-dir', type=Path, default=ROOT/'stm32/build/backups')
    args = p.parse_args()
    out = ROOT/'stm32/build'
    if args.profile != 'legacy':
        out /= args.profile
    manifest = json.loads((out/'wiring_profile.json').read_text(encoding='utf-8'))
    if manifest['profile'] != args.profile:
        p.error('Mismatched wiring profile')
    data = (out/'remote_control.bin').read_bytes()
    start = 0x08000000
    if len(data) < 8 or len(data) > 0x100000:
        p.error('Invalid image size')
    sp, pc = int.from_bytes(data[:4], 'little'), int.from_bytes(data[4:8], 'little')
    if not (0x20000000 < sp <= 0x20020000 and start <= pc < start+len(data) and pc & 1):
        p.error('Image has invalid F407 vectors')
    # F407ZG single-bank sector layout: 4x16K, 1x64K, 7x128K.
    boundaries = [0, 0x4000, 0x8000, 0xc000, 0x10000, 0x20000] + list(range(0x40000, 0x100001, 0x20000))
    count = next(i for i, end in enumerate(boundaries) if end >= len(data))
    directory = args.backup_dir/datetime.now().strftime('%Y%m%d-%H%M%S-%f')
    directory.mkdir(parents=True, exist_ok=False)
    result = dict(port=args.port, profile=args.profile, image=str(out/'remote_control.bin'),
                  size=len(data), sha256=hashlib.sha256(data).hexdigest(), verified=False,
                  erase_started=False, application_started=False)
    c = SerialConnection(args.port, args.baud)
    c.reset_active_high = True
    c.boot0_active_low = True
    c.connect()
    b = Stm32Bootloader(c, device_family='F4')
    try:
        b.reset_from_system_memory(); b.get(); b.detect_device()
        if b.device.product_id != 0x413 or b.get_flash_size() != 1024:
            raise RuntimeError('Expected the verified STM32F40x/41x 1MiB target')
        original = bytes(b.read_memory_data(start, boundaries[count]))
        if len(original) != boundaries[count]:
            raise RuntimeError('Incomplete backup; no erase performed')
        if bytes(b.read_memory_data(start, boundaries[count])) != original:
            raise RuntimeError('Unstable serial readback; no erase performed')
        (directory/'before.bin').write_bytes(original)
        result['backup_sha256'] = hashlib.sha256(original).hexdigest()
        print('Backup:', directory/'before.bin', flush=True)
        result['erase_started'] = True
        (directory/'result.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
        b.erase_memory(list(range(count)))
        b.write_memory_data(start, data)
        actual = bytes(b.read_memory_data(start, len(data)))
        if actual != data:
            raise RuntimeError('Flash readback verification failed; kept in ROM loader')
        result['verified'] = True
        # This board interlocks NRST with RTS/BOOT0. The generic reset_from_flash
        # releases RTS first and cannot assert NRST; it can leave ROM running.
        c.enable_boot0(False)
        b.go(start)
        result['application_started'] = True
        print('PASS: full Flash readback matches; ROM GO started the application.', flush=True)
    except Exception as error:
        result['error'] = str(error)
        if not result['erase_started']:
            # A backup failure must not strand a previously valid application.
            try:
                c.enable_boot0(False)
                b.go(start)
            except Exception:
                pass
        raise
    finally:
        (directory/'result.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
        c.disconnect()


if __name__ == '__main__':
    main()
