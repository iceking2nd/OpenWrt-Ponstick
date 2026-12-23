# SPDX-License-Identifier: GPL-2.0+
"""Assemble native PRX126 ROM records. Never replay them as raw MMIO."""
from hashlib import sha256
from pathlib import Path
import struct
import argparse

from inspect_prx import check, record, uimage

here = Path(__file__).resolve().parent
out = here / 'out'


def ddr():
    rows = (s.partition('#')[0].split() for s in (here/'sfp466.rom').read_text().splitlines())
    pairs = [(int(a, 16), int(v, 16)) for a, v in filter(bool, rows)]
    body = b''.join(struct.pack('>II', *pair) for pair in pairs)
    image = struct.pack('>II', 0x220cddf3, len(body)) + body
    check(sha256(image).hexdigest() ==
          '3429450dbc299709d2ee9d27d6158abfeece1a6d818ab368960cfddd8800ec72',
          'SFP 466 ROM sequence mismatch')
    return image


def prefix(dump):
    check(len(dump) == 1 << 20, 'expected mtd0')
    data = ddr()
    check(dump[0x800:0x800+len(data)] == data, 'not the SFP 466 profile')
    stage, end = record(dump, 0x800+len(data), 0x5509aaf6)
    check(stage[:4] == bytes.fromhex('a0001000'), 'wrong SPL entry')
    records = [struct.pack('>II', 0x5509aaf6, len(stage)), stage]
    for tag in (0x880077ff, 0x990066ff, 0x770888f7):
        value, end = record(dump, end, tag)
        records.append(struct.pack('>II', tag, len(value)) + value)
    check(value == stage[:4], 'wrong jump address')
    buf = dump[:0x800] + data + b''.join(records) + dump[end:0xf800]
    check(sha256(buf).hexdigest() ==
          '1e5455f60fa789cb268a89ce8bcd353cc8a64bf73851ff046e94ef4d1e6c47f8',
          'unexpected SFP bootstrap')
    uimage(dump[0xf800:], 0x05050503, 0xa0400000)
    return buf, stage[4:]


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mtd0', nargs='?', type=Path)
    args = parser.parse_args()
    out.mkdir(exist_ok=True)
    (out/'sfp466.ddr').write_bytes(ddr())
    if args.mtd0 is None:
        raise SystemExit(0)
    buf, spl = prefix(args.mtd0.read_bytes())
    (out/'sfp466.prefix').write_bytes(buf)
    print('SFP 466 ROM prefix identical, SPL bytes:', len(spl))
