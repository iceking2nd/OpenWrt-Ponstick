# SPDX-License-Identifier: GPL-2.0+
"""Offline regression against the user's original, unmodified Nokia backup."""
from pathlib import Path
import sys
from struct import unpack_from
from ssb import inspect, require

path = Path(sys.argv[1])
require(path.is_file(), 'expected regular mtd0 backup')
data = path.read_bytes()
report = inspect(data)
require(report['mtd0_sha256'] ==
        '2de6433ad786cce81cc15efdb1ed6f10085dc773d9d95693f99353961ae8e9e9',
        'different release; recheck BL2 offsets before using this test')
require(report['fip_size'] == 0x60e1b, 'FIP length')
base = report['fip_offsets'][0] + report['entries']['bl2']['offset']


def word(pos):
    return unpack_from('<I', data, pos)[0]


# BL2: jal get_image_base; jr ra with lui v0,0x8400 in the delay slot.
target = 0x98055000 + 0x358f0 - base
require(word(0x333d4) == 0x0c000000 | ((target >> 2) & 0x3ffffff), 'load base call')
require((word(0x358f0), word(0x358f4)) == (0x03e00008, 0x3c028400), 'load base')
require(word(0x333e0) == 0x24050005 and word(0x333e8) == 0x00403021, 'image arguments')
require(word(0x3341c) == 0x8c500008 and word(0x33430) == 0x0200f809, 'entry dispatch')
print('Nokia GPT, dual FIP, content digests and BL2 dispatch checked')

for pos, message in [
        (0x210, 'GPT CRC'), (0x438, 'GPT array CRC'),
        (0x20000, 'FIP header'), (0x20048, 'bl33 bounds'),
        (0x20050+7, 'bl33 bounds'), (0x20160, 'FIP terminator'),
        (0x20178, 'bl2 content digest mismatch'),
        (0x3b378, 'bl33 content digest mismatch'),
        (0x80ce7, 'bl33 content digest mismatch'),
        (0x100000+0x5f4c8, 'FIP copies differ')]:
    bad = bytearray(data)
    bad[pos] ^= 1
    try:
        inspect(bad)
    except ValueError as exc:
        require(str(exc) == message, str(exc))
    else:
        raise AssertionError(hex(pos))
    print(hex(pos), message, 'rejected')
require(data == path.read_bytes(), 'backup changed')
