# SPDX-License-Identifier: GPL-2.0+
"""Read-only Nokia XS-010S-Q SSB inventory. Never constructs or writes a FIP."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
from struct import unpack_from
from zlib import crc32

# Byte order on media, in the order used by this Nokia release.
UUIDS = {
    'bl2': '5ff9ec0b4d223e4da544c39d81c73f0a',
    'bl33': 'd6d0eea7fcead54b97829934f234b6e4',
    'trusted_key': '827ee890f860e411a1b4777a21b4f94c',
    'soc_key': '8ab8beccf960e4119ad0eb4822d8dcf8',
    'nontrusted_key': '8ad5832afb60e4118aafdf30bbc49859',
    'trusted_boot': 'd6e269ea5d63e4118d8c9fbabe9956a5',
    'soc_content': 'e2b20c205e63e4119ce8abccf92bb666',
    'nontrusted_content': '8ec4c1f35d63e411a7a987ee40b23fa7',
}
DIGEST_INFO = bytes.fromhex('3031300d060960864801650304020105000420')


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def parse_fip(data):
    require(unpack_from('<IIQ', data) == (0xaa640001, 0x12345678, 0), 'FIP header')
    end = 16 + 40 * (len(UUIDS) + 1)
    info, parts = {}, {}
    for i, (name, ident) in enumerate(UUIDS.items()):
        guid, off, size, flags = unpack_from('<16sQQQ', data, 16 + i*40)
        require(guid.hex() == ident and not flags, name + ' UUID/flags')
        require(off == end and size and off + size <= len(data), name + ' bounds')
        end = off + size
        parts[name] = data[off:end]
        info[name] = dict(offset=off, size=size, sha256=sha256(parts[name]).hexdigest())
    require(unpack_from('<16sQQQ', data, 16 + 40*len(UUIDS)) ==
            (bytes(16), end, 0, 0), 'FIP terminator')
    for image, cert in [('bl2', 'trusted_boot'), ('bl33', 'nontrusted_content')]:
        # A digest match alone is not certificate or chain verification.
        require(DIGEST_INFO + sha256(parts[image]).digest() in parts[cert],
                image + ' content digest mismatch')
    return data[:end], info


def inspect(data):
    require(len(data) == 4 << 20 and data[510:512] == b'\x55\xaa', 'mtd0 size/MBR')
    header = bytearray(data[512:604])
    require(header[:8] == b'EFI PART' and unpack_from('<I', header, 12)[0] == 92,
            'GPT header')
    expected, = unpack_from('<I', header, 16)
    header[16:20] = bytes(4)
    require(crc32(header) == expected, 'GPT CRC')
    lba, count, width, check = unpack_from('<QIII', header, 72)
    require((lba, count, width) == (2, 128, 128), 'GPT geometry')
    entries = data[1024:1024+count*width]
    require(crc32(entries) == check, 'GPT array CRC')
    require(not any(entries[256:]), 'unexpected partition')
    copies = []
    for i, bounds in enumerate(((256, 1032), (2048, 2824))):
        entry = entries[i*width:(i+1)*width]
        name = entry[56:].decode('utf-16-le').rstrip('\0')
        first, last = unpack_from('<QQ', entry, 32)
        require(name == f'fip{i}' and (first, last) == bounds, 'FIP partition')
        blob, info = parse_fip(data[first*512:(last+1)*512])
        copies.append(blob)
    require(copies[0] == copies[1], 'FIP copies differ')
    return dict(mtd0_sha256=sha256(data).hexdigest(), fip_offsets=[0x20000, 0x100000],
                fip_size=len(blob), entries=info, signatures_verified=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    parser.add_argument('--candidate', type=Path)
    args = parser.parse_args()
    require(args.backup.is_file(), 'expected regular mtd0 backup file')
    report = inspect(args.backup.read_bytes())
    if args.candidate:
        require(args.candidate.is_file(), 'expected regular BL33 file')
        payload = args.candidate.read_bytes()
        require(128 < len(payload) <= report['entries']['bl33']['size']
                and not len(payload) % 4, 'BL33 size/alignment')
        report['unsigned_candidate'] = dict(uuid_bytes=UUIDS['bl33'], entry='0x84000000',
                                            size=len(payload), sha256=sha256(payload).hexdigest(),
                                            requires_vendor_signing=True)
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
