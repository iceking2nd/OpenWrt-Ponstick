# SPDX-License-Identifier: GPL-2.0+
"""Test the RAM binaries only. No hardware, serial or network connection."""
import subprocess
import sys
import struct
from pathlib import Path
from make_rescue import here, board, images

cases = ('infoB installerB autoA chainA chainB correctedB sqA sqB manualB fallback fallbackecc badid disagree '
         'dynamic badenv badblock badroot ecc timeout dtb badslot badmarker '
         'badcrc ram netB netsqA netbad').split()


def check_archive():
    image = (here/'out/saturn-rescue.bin').read_bytes()
    kernel, = images.glob('*-erofs-kernel-uImage.bin')
    assert image.startswith(kernel.read_bytes())
    start = (kernel.stat().st_size + 7) & ~7
    dtb = board()
    assert image[start:start+len(dtb)] == dtb
    pos = (start + len(dtb) + 4095) & ~4095
    files = {}
    while True:
        assert image[pos:pos+6] == b'070701'
        fields = [int(image[i:i+8], 16) for i in range(pos+6, pos+110, 8)]
        end = pos + 110 + fields[11]
        name = image[pos+110:end-1].decode()
        assert not image[end-1] and name not in files
        pos = (end + 3) & ~3
        data = image[pos:pos+fields[6]]
        assert len(data) == fields[6]
        pos = (pos + fields[6] + 3) & ~3
        if name == 'TRAILER!!!':
            assert not any(image[pos:])
            break
        files[name] = fields, data
    assert files['init'][0][1] == 0o100755
    subprocess.run(['sh', '-n'], input=files['init'][1], check=True)
    assert files['bin/sh'][1] == b'busybox'
    assert files['dev/console'][0][9:11] == [5, 1]
    assert all(files[f'dev/mtd{i}ro'][0][9:11] == [90, 2*i+1] for i in range(13))
    assert not any(name.startswith('etc/') for name in files)
    for name in ('bin/busybox', 'lib/ld.so.1', 'lib/libcrypt.so.1', 'lib/libm.so.6',
                 'lib/libresolv.so.2', 'lib/libgcc_s.so.1', 'lib/libc.so.6'):
        elf = files[name][1]
        assert elf[:6] == b'\x7fELF\x01\x01' and struct.unpack_from('<H', elf, 18)[0] == 8
    print('Rescue CPIO checked', flush=True)


if __name__ == '__main__':
    check_archive()
    args = sys.argv[1:]
    bl33 = args[:1] == ['--bl33']
    binary = 'out/bl33/bl33.unsigned.bin' if bl33 else 'out/u-boot.bin'
    prefix = 'bl33:' if bl33 else 'boot:'
    all_cases = cases + (['saveenv', 'bootcount', 'rollback'] if bl33 else [])
    for case in (args[1:] if bl33 else args) or all_cases:
        if case not in all_cases:
            raise ValueError(case)
        subprocess.run([sys.executable, 'test-net.py', binary, prefix+case],
                       cwd=here, check=True)
