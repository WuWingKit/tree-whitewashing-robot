"""Build an STM32F407 resident loader, two linked apps and the cloud OTA package."""
from pathlib import Path
import argparse
import struct
import zlib

from build_stm32 import build, ROOT

SLOTS = (0x08020000, 0x08040000)
SLOT_SIZE = 0x20000
FOOTER_OFFSET = SLOT_SIZE - 32
IMAGE_MAGIC = b'TRSTM42\0'
FOOTER_MAGIC = 0x3141544f

def application(path, base):
    data = path.read_bytes()
    data += b'\xff' * (-len(data) % 4)
    if not 1024 <= len(data) <= FOOTER_OFFSET:
        raise ValueError('STM32 application does not fit its slot')
    sp, reset = struct.unpack_from('<2I', data)
    if not (0x20000000 < sp <= 0x20020000 and sp % 8 == 0 and reset & 1 and
            base <= reset < base + len(data)):
        raise ValueError(f'STM32 image is not linked for {base:#010x}')
    return data

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--keil', type=Path, default=Path('E:/Keil_v5'))
    p.add_argument('--wheel-mode', choices=['off','feedback','pid'], default='off')
    args = p.parse_args()
    wheel_mode={'off':0,'feedback':1,'pid':2}[args.wheel_mode]
    folder='pcb_v2_iap' if not wheel_mode else f'pcb_v2_iap_{args.wheel_mode}'
    output = ROOT/'stm32/build'/folder
    build(args.keil, 'pcb_v2', output/'boot', limit=0x4000, boot=True)
    apps = []
    for slot, address in zip(('a', 'b'), SLOTS):
        build(args.keil, 'pcb_v2', output/slot, address, FOOTER_OFFSET,wheel_mode=wheel_mode)
        apps.append(application(output/slot/'remote_control.bin', address))
    header = struct.pack('<8s4I', IMAGE_MAGIC, len(apps[0]), zlib.crc32(apps[0]), len(apps[1]), zlib.crc32(apps[1]))
    (output/'stm32_ota.bin').write_bytes(header + b''.join(apps))
    a = apps[0]
    footer = struct.pack('<6I', FOOTER_MAGIC, len(a), zlib.crc32(a), 1, 0, 0)
    (output/'install_slot_a_footer.bin').write_bytes(footer)
    (output/'install_slot_a.bin').write_bytes(a)
    print(f'STM32 IAP package: {output / "stm32_ota.bin"}')

if __name__ == '__main__':
    main()
