# SPDX-License-Identifier: GPL-2.0+
"""Read-only comparison of PRX126 factory dumps and OpenWrt handoff images."""
import argparse
import hashlib
import lzma
from pathlib import Path
import re
import struct
import tarfile
import zlib


def check(ok, why):
    if not ok:
        raise ValueError(why)


def uimage(b, fmt, addr):
    check(len(b) >= 64, 'short uImage')
    magic, hc, _, n, load, entry, dc, kind = struct.unpack_from('>8I', b)
    check(magic == 0x27051956 and load == entry == addr and kind == fmt,
          'unexpected uImage target')
    check(zlib.crc32(b[:4]+bytes(4)+b[8:64]) == hc, 'header CRC')
    data = b[64:64+n]
    check(n > 0 and len(data) == n and zlib.crc32(data) == dc, 'data size or CRC')
    return data


def record(b, pos, tag):
    k, n = struct.unpack_from('>2I', b, pos)
    check(k == tag and n <= len(b)-pos-8, f'bad record at {pos:#x}')
    return b[pos+8:pos+8+n], pos+8+n


def inspect(path, profile):
    b = path.read_bytes()
    check(len(b) == 1 << 20, 'expected 1 MiB dump')
    init, pos = record(b, 0x800, 0x220cddf3)
    pairs = list(struct.iter_unpack('>II', init))
    regs = dict(pairs)
    print(profile, hashlib.sha256(b).hexdigest())
    print(f'init bytes={len(init):#x}, pairs={len(pairs)}, stage record={pos:#x}')
    stage, end = record(b, pos, 0x5509aaf6)
    check(stage[:4] == bytes.fromhex('a0001000'), 'unexpected bootstrap address')
    print(f'bootstrap body [{pos+12:#x}, {end:#x}), bytes={len(stage)-4}')
    for tag in (0x880077ff, 0x990066ff, 0x770888f7):
        item, end = record(b, end, tag)
    check(item == stage[:4] and end <= 0x8000, 'unexpected final record')
    for addr in (0xb6200064, 0xb6200068, 0xb620006c, 0xb2100064, 0xb2200014):
        values = [f'{v:#010x}' for a, v in pairs if a == addr]
        print(f'  {addr:#010x}', ','.join(values) or 'inherited')
    mult = regs[0xb620006c] & 0xfff
    pre = (regs[0xb620006c] >> 18) & 63
    post = {1: 2, 2: 3}[regs[0xb6200068] & 15]
    print(f'Assuming integer PLL and 40 MHz: DDR={40*mult/pre/post:.3f} MHz')
    raw = uimage(b[0xf800:], 0x05050503, 0xa0400000)
    check(raw[:5] == bytes.fromhex('5d00008000'), 'LZMA properties')
    length = int.from_bytes(raw[5:13], 'little')
    check(0 < length <= 4 << 20, 'LZMA size')
    lz = lzma.LZMADecompressor(format=lzma.FORMAT_RAW,
        filters=[dict(id=lzma.FILTER_LZMA1, dict_size=8388608, lc=3, lp=0, pb=2)])
    program = lz.decompress(raw[13:], max_length=length)
    check(len(program) == length, 'truncated main image')
    print(f'legacy uImage [0xf800,{0xf840+len(raw):#x}), stored={len(raw)}, decoded={length}')
    print(re.search(rb'U-Boot 2016.07-[ -~]+', program)[0].decode())
    env = dict(line.split(b'=', 1) for line in program.split(b'\0')
               if re.fullmatch(rb'[a-zA-Z0-9_\-]+=[ -~]{1,1024}', line))
    for name in (b'machtype', b'u-boot', b'run_bootcore'):
        print(name.decode(), env[name].decode())
    check(env[b'u-boot'] == f'uboot-prx126-{profile}-qspi-nand/u-boot-nand.bin'.encode(),
          'image profile does not match input order')
    check(b'secboot load_os 0x88000000 0xA0400000 0x800000' in env[b'run_bootcore'],
          'unexpected Bootcore loading contract')
    return b[:0x800], stage, b[0x8000:0xf800], env


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    for field in ('sfp', 'eva', 'sysupgrade'):
        ap.add_argument(field, type=Path)
    args = ap.parse_args()
    sfp, eva = inspect(args.sfp, 'sfp'), inspect(args.eva, 'eva')
    check(sfp[:3] == eva[:3], 'bootstrap segments differ')
    for key in (b'run_bootcore', b'flash_flash', b'mtdparts', b'loadaddr',
                b'bootcmd', b'switchbankA', b'switchbankB'):
        check(sfp[3][key] == eva[3][key], 'handoff mismatch: ' + key.decode())
    print('Page zero, bootstrap, 0x8000..0xf7ff and selected environment commands match')
    prefix = 'sysupgrade-maxlinear_prx126-sfp-pon/'
    with tarfile.open(args.sysupgrade) as archive:
        bc = archive.extractfile(prefix+'bootcore').read()
        kernel = archive.extractfile(prefix+'kernel').read()
    image = Path(__file__).resolve().parent/'out/bootcore.uimg'
    rebuilt = uimage(image.read_bytes(), 0x05050200, 0x88000000)
    check(rebuilt == uimage(bc, 0x05050200, 0x88000000), 'different Bootcore build')
    print(f'OpenWrt Bootcore payload matches: {len(rebuilt)} bytes')
    uimage(kernel, 0x05050203, 0xa0020000)
    print('OpenWrt SFP kernel CRC and load/entry 0xa0020000 verified')


if __name__ == '__main__':
    main()
