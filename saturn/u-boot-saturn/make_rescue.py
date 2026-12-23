# SPDX-License-Identifier: GPL-2.0+
"""Build the NAND-independent RAM rescue payload from local OpenWrt artifacts."""
from pathlib import Path
import gzip
import hashlib
import re
import struct
import zlib

here = Path(__file__).resolve().parent
tree = here.parents[1]
images = tree / 'bin/targets/cortina/saturn-glibc'


def board():
    source = (here.parent / 'saturn_upgrade.sh').read_text()
    body = source.split('embedded_dtb() {', 1)[1].split('\n}', 1)[0]
    dtb = gzip.decompress(bytes(int(x, 8) for x in re.findall(r'\\([0-7]{3})', body)))
    if hashlib.sha256(dtb).hexdigest() != 'fabeab3ec493f264eec3410a86e97338e82101f14831202c1422336f3c77b7b4':
        raise ValueError('Review installer DTB before updating')
    return dtb


def pad(data, alignment):
    return data + bytes(-len(data) % alignment)


def cpio(root):
    result = bytearray()

    def add(name, mode, data=b'', major=0, minor=0):
        path = name.encode() + b'\0'
        fields = (len(result)+1, mode, 0, 0, 1, 0, len(data), 0, 0,
                  major, minor, len(path), 0)
        h = b'070701' + b''.join(b'%08x' % f for f in fields)
        result.extend(pad(h + path, 4) + pad(data, 4))

    for name in ('bin', 'dev', 'etc', 'lib', 'proc', 'sys', 'tmp', 'mnt', 'run'):
        add(name, 0o40755)
    add('dev/console', 0o20600, major=5, minor=1)
    add('dev/null', 0o20666, major=1, minor=3)
    for index in range(12):
        add(f'dev/mtd{index}ro', 0o20400, major=90, minor=2*index+1)
    add('bin/busybox', 0o100755, (root / 'bin/busybox').read_bytes())
    applets = {p.name for folder in ('bin', 'sbin', 'usr/bin', 'usr/sbin')
               for p in (root / folder).iterdir()
               if p.is_symlink() and p.readlink().name == 'busybox'}
    if not {'sh', 'mount', 'cat', 'sleep'} <= applets:
        raise ValueError('Missing rescue applets')
    for applet in sorted(applets):
        add('bin/' + applet, 0o120777, b'busybox')
    for lib in ('ld.so.1', 'libcrypt.so.1', 'libc.so.6', 'libm.so.6',
                'libresolv.so.2', 'libgcc_s.so.1'):
        path = root / 'lib' / lib
        if not path.exists():
            path = root / 'usr/lib' / lib
        add('lib/' + lib, 0o100755, path.read_bytes())
    add('init', 0o100755, b"""#!/bin/sh
export PATH=/bin
mount -t proc proc /proc
mount -t sysfs sysfs /sys
echo 'Saturn rescue in RAM. No persistent overlay mounted.'
cat /proc/mtd
while :; do
    /bin/sh -i </dev/console >/dev/console 2>&1
    sleep 1
done
""")
    add('TRAILER!!!', 0)
    return pad(result, 512)


if __name__ == '__main__':
    root, = tree.glob('build_dir/target-mipsel*/root-cortina')
    kernel, = images.glob('*-erofs-kernel-uImage.bin')
    raw = kernel.read_bytes()
    if raw[:4] != bytes.fromhex('27051956') or struct.unpack_from('>I', raw, 12)[0] + 64 != len(raw):
        raise ValueError('Need an unpadded generic uImage')
    blob = pad(pad(raw, 8) + board(), 4096) + cpio(root)
    if len(blob) > 24 << 20:
        raise ValueError('Rescue payload exceeds RAM window')
    (here / 'out').mkdir(exist_ok=True)
    dest = here / 'out/saturn-rescue.bin'
    dest.write_bytes(blob)
    with (here / 'out/SHA256SUMS').open('w') as sums:
        for name in ('u-boot.bin', dest.name):
            digest = hashlib.sha256((here / 'out' / name).read_bytes()).hexdigest()
            sums.write(f'{digest}  {name}\n')
    print(f'netboot ram {dest.name} {zlib.crc32(blob):08x}')
