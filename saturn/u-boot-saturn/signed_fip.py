# SPDX-License-Identifier: GPL-2.0+
"""Offline XS-010S-Q signing request and authenticated single-FIP assembly."""
import argparse
from datetime import datetime, timezone
from hashlib import sha256
import json
from pathlib import Path
from struct import pack
from zipfile import ZipFile

from cryptography import x509
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
from cryptography.x509.oid import SignatureAlgorithmOID

from ssb import DIGEST_INFO, UUIDS, inspect, parse_fip, require

STOCK = '2de6433ad786cce81cc15efdb1ed6f10085dc773d9d95693f99353961ae8e9e9'
CAPACITY = (1032 - 256 + 1) * 512
PREFIX = '1.3.6.1.4.1.4128.2100.'
LEAF = 'nontrusted_content'


def read_file(path, limit):
    require(path.is_file() and 0 < path.stat().st_size <= limit, 'file type/size')
    return path.read_bytes()


def stock(data):
    require(sha256(data).hexdigest() == STOCK, 'wrong Nokia reference')
    report = inspect(data)
    start = report['fip_offsets'][0]
    blob = data[start:start+report['fip_size']]
    parts = {k: blob[v['offset']:v['offset']+v['size']]
             for k, v in report['entries'].items()}
    verify(parts)
    return blob, parts


def certificate(raw):
    c = x509.load_der_x509_certificate(raw)
    require(c.public_bytes(Encoding.DER) == raw, 'certificate DER')
    require(c.signature_algorithm_oid == SignatureAlgorithmOID.RSA_WITH_SHA256,
            'unexpected signature profile')
    now = datetime.now(timezone.utc)
    require(c.not_valid_before_utc <= now <= c.not_valid_after_utc, 'certificate validity')
    c.verify_directly_issued_by(c)
    return c


def spki(c):
    return c.public_key().public_bytes(Encoding.DER, PublicFormat.SubjectPublicKeyInfo)


def extension(c, number):
    ext = c.extensions.get_extension_for_oid(x509.ObjectIdentifier(PREFIX + str(number)))
    require(ext.critical and isinstance(ext.value, x509.UnrecognizedExtension),
            'expected critical firmware extension')
    return ext.value.value


def verify(parts):
    # The trust anchor and all non-leaf objects come from the pinned backup.
    certs = {k: certificate(parts[k]) for k in list(UUIDS)[2:]}
    root = certs['trusted_key']
    require(spki(root) == spki(certs['trusted_boot']), 'BL2 signing key')
    for parent, oid, child in [('trusted_key', 302, 'soc_key'),
                               ('trusted_key', 303, 'nontrusted_key'),
                               ('soc_key', 501, 'soc_content'),
                               ('nontrusted_key', 1101, LEAF)]:
        require(extension(certs[parent], oid) == spki(certs[child]), child + ' signing key')
    for image, name, oid in [('bl2', 'trusted_boot', 201), ('bl33', LEAF, 1201)]:
        require(extension(certs[name], oid) == DIGEST_INFO + sha256(parts[image]).digest(),
                image + ' signed digest')
    leaf = certs[LEAF]
    require({e.oid.dotted_string for e in leaf.extensions if e.critical} ==
            {PREFIX+'2', PREFIX+'1201'}, 'unsupported content certificate')
    require(extension(leaf, 2) == extension(certs['nontrusted_key'], 2),
            'counter differs from pinned profile')


def check_payload(payload, parts):
    require(128 < len(payload) <= len(parts['bl33']) and len(payload) % 4 == 0,
            'BL33 size/alignment')


def request(parts, payload, path):
    check_payload(payload, parts)
    require(payload != parts['bl33'], 'expected new BL33')
    info = dict(purpose='Vendor signing request only; not a flash image',
                reference_mtd0_sha256=STOCK, preserve_bl2_sha256=sha256(parts['bl2']).hexdigest(),
                bl33_uuid_on_media=UUIDS['bl33'], entry='0x84000000',
                bl33_size=len(payload), bl33_sha256=sha256(payload).hexdigest(),
                signing_spki_sha256=sha256(extension(certificate(parts['nontrusted_key']), 1101)).hexdigest(),
                response='Non-Trusted Firmware Content Certificate, DER, original Nokia profile',
                digest_oid=PREFIX+'1201', signature_profile='sha256WithRSAEncryption',
                fip_capacity=CAPACITY, unchanged_objects={
                    k: sha256(v).hexdigest() for k, v in parts.items() if k not in ('bl33', LEAF)})
    with ZipFile(path, 'x') as z:
        z.writestr('request.json', json.dumps(info, indent=2) + '\n')
        z.writestr('bl33.unsigned.bin', payload)


def assemble(data, payload, signed_der):
    original, parts = stock(data)
    check_payload(payload, parts)
    require(certificate(signed_der).subject == certificate(parts[LEAF]).subject,
            'wrong certificate role')
    parts.update(bl33=payload, nontrusted_content=signed_der)
    verify(parts)
    # Same eight-entry order, no gaps, absolute offsets within one FIP.
    toc = bytearray(original[:16])
    body = bytearray()
    start = 16 + 40 * (len(UUIDS) + 1)
    for name, guid in UUIDS.items():
        item = parts[name]
        toc.extend(pack('<16sQQQ', bytes.fromhex(guid), start+len(body), len(item), 0))
        body.extend(item)
    toc.extend(pack('<16sQQQ', bytes(16), start+len(body), 0, 0))
    result = bytes(toc + body)
    require(len(result) <= CAPACITY, 'FIP exceeds GPT partition')
    blob, entries = parse_fip(result)
    require(blob == result, 'FIP trailing data')
    for k, v in entries.items():
        require(result[v['offset']:v['offset']+v['size']] == parts[k], k + ' round trip')
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    modes = parser.add_subparsers(dest='action', required=True)
    modes.add_parser('verify')
    for mode in ('request', 'assemble'):
        sub = modes.add_parser(mode)
        sub.add_argument('payload', type=Path)
        if mode == 'assemble':
            sub.add_argument('certificate', type=Path)
        sub.add_argument('output', type=Path)
    args = parser.parse_args()
    data = read_file(args.backup, 4 << 20)
    blob, parts = stock(data)
    if args.action == 'verify':
        require(assemble(data, parts['bl33'], parts[LEAF]) == blob, 'stock round trip')
        print('Pinned Nokia FIP verified and reproduced in memory:', len(blob), 'bytes')
        return
    payload = read_file(args.payload, len(parts['bl33']))
    if args.action == 'request':
        request(parts, payload, args.output)
    else:
        result = assemble(data, payload, read_file(args.certificate, 16384))
        with args.output.open('xb') as output:
            output.write(result)
    print(args.output, sha256(args.output.read_bytes()).hexdigest())


if __name__ == '__main__':
    try:
        main()
    except (OSError, ValueError, InvalidSignature, x509.ExtensionNotFound) as exc:
        raise SystemExit('Rejected: ' + (str(exc) or type(exc).__name__))
