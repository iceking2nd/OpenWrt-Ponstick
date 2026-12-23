# SPDX-License-Identifier: GPL-2.0+
"""Read-only inventory and entry replay for the three pinned stock releases."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import runpy
from struct import unpack_from
from zlib import crc32

import unicorn.mips_const as reg
from signed_fip import read_file, verify
from ssb import parse_fip, require

ROOT = Path(__file__).resolve().parent
refs = runpy.run_path(str(ROOT / 'compare-signers.py'))['REFERENCES']
model = runpy.run_path(str(ROOT / 'analyze-bl2-hardware.py'))


def entry(code):
    # No ROM emulation. Start at the same assumed linked address for each
    # BL2 and stop before executing any platform initialization.
    base = model['BASE']
    sim = model['Model'](code)
    m = sim.m
    require(len(code) == 111104, 'BL2 size')
    # Decode only the JAL into the platform function, which varies per build.
    ins, = unpack_from('<I', code, 0x44)
    require(ins >> 26 == 3, 'unexpected entry instruction')
    stop = (base & 0xf0000000) | ((ins & 0x3ffffff) << 2)
    require(base < stop < base + len(code), 'entry call bounds')
    m.mem_write(0x180711fc, b'\xa5' * 0x2a18)
    sim.run(base, 0x1234abcd, stop=stop)
    require(m.reg_read(reg.UC_MIPS_REG_A0) == 0x1234abcd, 'argument changed')
    require(m.reg_read(reg.UC_MIPS_REG_SP) == 0x98071200, 'stack top')
    require(m.mem_read(0x180711fc, 0x2a18) == b'\xa5'*4 + bytes(0x2a10) + b'\xa5'*4,
            'clear range or adjacent words')
    return dict(assumed_base=hex(base), stack_top='0x98071200', a0_preserved=True,
                cleared_bytes=0x2a10, platform_entry=hex(stop))


def inventory(path, digest):
    data = read_file(path, 4 << 20)
    require(sha256(data).hexdigest() == digest, 'unrecognized backup')
    require(data[510:512] == b'\x55\xaa', 'MBR signature')
    header = bytearray(data[512:604])
    require(header[:8] == b'EFI PART' and unpack_from('<I', header, 12)[0] == 92, 'GPT')
    expected, = unpack_from('<I', header, 16)
    header[16:20] = bytes(4)
    require(crc32(header) == expected, 'GPT header CRC')
    lba, count, width, check = unpack_from('<QIII', header, 72)
    require((lba, count, width) == (2, 128, 128), 'GPT geometry')
    table = data[1024:1024+count*width]
    require(crc32(table) == check and not any(table[256:]), 'GPT array')
    copies = []
    partitions = []
    prev = 33
    for i in range(2):
        record = table[i*width:(i+1)*width]
        name = record[56:].decode('utf-16-le').rstrip('\0')
        first, last = unpack_from('<QQ', record, 32)
        require(name == f'fip{i}' and prev < first <= last < len(data)//512, 'FIP partition')
        prev = last
        blob, items = parse_fip(data[first*512:(last+1)*512])
        parts = {k: blob[e['offset']:e['offset']+e['size']] for k, e in items.items()}
        verify(parts)
        copies.append(blob)
        partitions.append(dict(name=name, bytes=(last-first+1)*512))
    require(copies[0] == copies[1], 'FIP mismatch')
    code = parts['bl2']
    built = re.search(rb'Built : ([^\x00\n]{1,40})', code)
    require(built is not None, 'build stamp')
    return dict(mtd0_sha256=digest, partitions=partitions, fip_bytes=len(blob),
                identical_fip_payloads=True, certificate_signatures_per_copy=6,
                bl2_bytes=len(code), bl2_sha256=sha256(code).hexdigest(),
                build_stamp=built[1].decode(), replay=entry(code))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    for vendor in refs:
        parser.add_argument(vendor, type=Path)
    args = parser.parse_args()
    reports = {k: inventory(getattr(args, k), v) for k, v in refs.items()}
    print(json.dumps(dict(images=reports, bootrom_executed=False,
                          bootrom_authentication_policy='unknown'), indent=2))
