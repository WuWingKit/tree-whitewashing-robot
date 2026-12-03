"""Install the V4.2 F407 OTA loader and a confirmed A slot via the USB ROM loader."""
from datetime import datetime
from hashlib import sha256
from pathlib import Path
import argparse
import json
import struct
import zlib

from build_stm32_iap import FOOTER_OFFSET, FOOTER_MAGIC, SLOTS, application
from prepare import ROOT

def main():
    from stm32loader.uart import SerialConnection
    from stm32loader.bootloader import Stm32Bootloader
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--port', required=True)
    p.add_argument('--baud', type=int, default=57600)
    args = p.parse_args()
    folder = ROOT/'stm32/build/pcb_v2_iap'
    boot = (folder/'boot/remote_control.bin').read_bytes()
    start = 0x08000000
    stack, reset = struct.unpack_from('<2I', boot)
    if not (4096 <= len(boot) <= 0x4000 and 0x20000000 < stack <= 0x20020000 and
            reset & 1 and start <= reset < start + len(boot)):
        p.error('Wrong boot image or boot sector overflow')
    slot = SLOTS[0]
    app = application(folder/'a/remote_control.bin', slot)
    footer = struct.pack('<6I', FOOTER_MAGIC, len(app), zlib.crc32(app), 1, 0, 0)
    backup = ROOT/'stm32/build/backups'/datetime.now().strftime('%Y%m%d-%H%M%S-%f-iap')
    backup.mkdir(parents=True)
    result = dict(port=args.port, boot_sha256=sha256(boot).hexdigest(),
                  app_sha256=sha256(app).hexdigest(), verified=False, application_started=False)
    connection = SerialConnection(args.port, args.baud)
    connection.reset_active_high = True
    connection.boot0_active_low = True
    connection.connect()
    loader = Stm32Bootloader(connection, device_family='F4')
    boot_modified = False
    try:
        loader.reset_from_system_memory()
        loader.get()
        loader.detect_device()
        if loader.device.product_id != 0x413 or loader.get_flash_size() != 1024:
            raise RuntimeError('Expected verified STM32F407 1 MiB target')
        for name, address, length in [('startup', start, 0x8000), ('slot_a', slot, 0x20000),
                                      ('slot_b', SLOTS[1], 0x20000)]:
            original = bytes(loader.read_memory_data(address, length))
            if len(original) != length or bytes(loader.read_memory_data(address, length)) != original:
                raise RuntimeError('Unstable backup, no erase performed')
            (backup/(name+'.bin')).write_bytes(original)
            print(f'Backed up and verified {name}: {length} bytes', flush=True)
        print('Backup:', backup, flush=True)
        # If either slot already held an IAP app, preserve it as backup
        # and leave its OTA generation intact instead of reinstalling.
        for name in ('slot_a', 'slot_b'):
            if (backup/(name+'.bin')).read_bytes()[FOOTER_OFFSET:FOOTER_OFFSET+4] == struct.pack('<I', FOOTER_MAGIC):
                raise RuntimeError('An STM32 IAP slot already exists; use the existing cloud updater')
        loader.erase_memory([5])
        for address, payload in ((slot, app), (slot+FOOTER_OFFSET, footer)):
            loader.write_memory_data(address, payload)
            if bytes(loader.read_memory_data(address, len(payload))) != payload:
                raise RuntimeError('A slot readback mismatch; original startup is untouched')
        boot_modified = True
        loader.erase_memory([0])
        loader.write_memory_data(start, boot)
        if bytes(loader.read_memory_data(start, len(boot))) != boot:
            raise RuntimeError('Boot readback mismatch; ROM loader remains available for recovery')
        result['verified'] = True
        connection.enable_boot0(False)
        loader.go(start)
        result['application_started'] = True
        print('PASS: loader, slot A and footer verified; ROM GO started the loader.', flush=True)
    except Exception as error:
        result['error'] = str(error)
        if not boot_modified:
            try:
                connection.enable_boot0(False)
                loader.go(start)
            except Exception:
                pass
        raise
    finally:
        (backup/'result.json').write_text(json.dumps(result, indent=2), encoding='utf-8')
        connection.disconnect()

if __name__=='__main__':
    main()
