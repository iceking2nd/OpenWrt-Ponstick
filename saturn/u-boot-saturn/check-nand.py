# SPDX-License-Identifier: GPL-2.0+
"""Read-only XS-010S-Q NAND packaging preflight. Output is JSON, never a boot image."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
from struct import unpack_from
from zipfile import ZipFile
from zlib import crc32

from signed_fip import CAPACITY, LEAF, STOCK, assemble, check_payload, read_file, stock
from ssb import inspect, require


def preflight(reference, payload):
    original, parts = stock(reference)
    check_payload(payload, parts)
    require(payload != parts['bl33'], 'expected a new BL33 candidate')
    # Repack the signed original through the normal signature checks. Rebuild
    # both partition contents, including slack, without copying their old data.
    packed = assemble(reference, parts['bl33'], parts[LEAF])
    require(packed == original, 'stock FIP differs')
    layout = inspect(reference)
    rebuilt = bytearray()
    cursor = 0
    partitions = []
    estimate = len(packed) - len(parts['bl33']) + len(payload)
    for i, start in enumerate(layout['fip_offsets']):
        first, last = unpack_from('<QQ', reference, 1024 + i*128 + 32)
        end = (last + 1)*512
        capacity = end - start
        require(first*512 == start and cursor <= start < end <= len(reference),
                'invalid partition extent')
        require(capacity == CAPACITY and max(len(packed), estimate) <= capacity,
                'insufficient FIP space')
        rebuilt.extend(reference[cursor:start])
        rebuilt.extend(packed.ljust(capacity, b'\0'))
        cursor = end
        partitions.append(dict(name=f'fip{i}', offset=start, capacity=capacity,
                               estimated_free_bytes=capacity-estimate))
    rebuilt.extend(reference[cursor:])
    require(rebuilt == reference and inspect(rebuilt) == layout, 'SSB round trip')
    # No candidate FIP may be produced with a certificate for a different payload.
    try:
        assemble(reference, payload, parts[LEAF])
    except ValueError as exc:
        if str(exc) != 'bl33 signed digest':
            raise
    else:
        raise ValueError('unexpected stock certificate match')

    return dict(reference_mtd0_sha256=STOCK, reference_bytes=len(reference),
                stock_signatures_verified=True, stock_repack_byte_identical=True,
                stock_fip_bytes=len(packed), partitions=partitions,
                preserved_bl2_sha256=sha256(parts['bl2']).hexdigest(),
                candidate_sha256=sha256(payload).hexdigest(), candidate_bytes=len(payload),
                candidate_crc32=f'{crc32(payload):08x}',
                assumed_certificate_bytes=len(parts[LEAF]), estimated_fip_bytes=estimate,
                stock_certificate_rejected_for_candidate=True, signed_candidate=False,
                nand_image_generated=False, cold_boot_tested=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    parser.add_argument('build', type=Path, help='BL33 build directory')
    args = parser.parse_args()
    payload = read_file(args.build/'bl33.unsigned.bin', CAPACITY)
    require(payload[128:] == read_file(args.build/'u-boot.bin', CAPACITY), 'BL33 body mismatch')
    report = preflight(read_file(args.backup, 4 << 20), payload)
    with ZipFile(args.build/'nokia-signing-request.zip') as request:
        require(sorted(request.namelist()) == ['bl33.unsigned.bin', 'request.json'],
                'unexpected signing request files')
        info = json.loads(request.read('request.json'))
        require(request.read('bl33.unsigned.bin') == payload and
                info['bl33_sha256'] == report['candidate_sha256'] and
                info['bl33_size'] == len(payload) and info['reference_mtd0_sha256'] == STOCK and
                info['preserve_bl2_sha256'] == report['preserved_bl2_sha256'],
                'stale signing request')
    report['request_matches_candidate'] = True
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
