# SPDX-License-Identifier: GPL-2.0+
"""Offline tests. The ephemeral test key never signs device firmware."""
from datetime import datetime, timedelta, timezone
from hashlib import sha256
import json
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

from cryptography import x509
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.hazmat.primitives.serialization import Encoding

import signed_fip as fip
from ssb import require

here = Path(__file__).resolve().parent
backup = Path(sys.argv[1])
data = fip.read_file(backup, 4 << 20)
blob, parts = fip.stock(data)
candidate = here/'out/bl33/bl33.unsigned.bin'
payload = candidate.read_bytes()
require(fip.assemble(data, parts['bl33'], parts[fip.LEAF]) == blob, 'stock repack')
print('PASS stock six signatures, key links, both signed digests and round trip')

# Isolated public-key verification fixture. No OEM certificate fields or key material.
now = datetime.now(timezone.utc)
key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
name = x509.Name([x509.NameAttribute(x509.NameOID.COMMON_NAME, 'Offline unit test')])
test_cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name)
             .public_key(key.public_key()).serial_number(x509.random_serial_number())
             .not_valid_before(now - timedelta(minutes=1))
             .not_valid_after(now + timedelta(minutes=5))
             .sign(key, hashes.SHA256()).public_bytes(Encoding.DER))
fip.certificate(test_cert)
try:
    fip.verify(dict(parts, nontrusted_content=test_cert))
except ValueError as exc:
    require(str(exc) == 'nontrusted_content signing key', 'unexpected key check')
else:
    raise AssertionError('unrelated key accepted')
print('PASS unrelated local signer rejected')

with TemporaryDirectory() as directory:
    root = Path(directory)
    request = root/'request.zip'
    fip.request(parts, payload, request)
    with ZipFile(request) as z:
        require(z.namelist() == ['request.json', 'bl33.unsigned.bin'], 'unexpected file')
        info = json.loads(z.read('request.json'))
        require(z.read('bl33.unsigned.bin') == payload and
                info['bl33_sha256'] == sha256(payload).hexdigest() and
                info['preserve_bl2_sha256'] == sha256(parts['bl2']).hexdigest(), 'request')
    print('PASS request contents')
    # Only a report is expected. No unsigned NAND image is produced.
    request.rename(root/'nokia-signing-request.zip')
    (root/'bl33.unsigned.bin').write_bytes(payload)
    (root/'u-boot.bin').write_bytes(candidate.with_name('u-boot.bin').read_bytes())
    check = [sys.executable, here/'check-nand.py', backup, root]
    result = json.loads(subprocess.check_output(check))
    require(result['stock_repack_byte_identical'] and not result['nand_image_generated']
            and result['candidate_sha256'] == sha256(payload).hexdigest(), 'packaging report')
    for slot in result['partitions']:
        require(slot['estimated_free_bytes'] == slot['capacity'] - len(blob)
                + len(parts['bl33']) - len(payload), 'capacity calculation')
    bad = bytearray(data)
    bad[0x100000 + 0x178] ^= 1
    changed = root/'changed.bin'
    changed.write_bytes(bad)
    for i, error in enumerate(('wrong Nokia reference', 'BL33 body mismatch',
                               'stale signing request')):
        if i == 1:
            altered = payload[:-1] + bytes([payload[-1] ^ 1])
            (root/'bl33.unsigned.bin').write_bytes(altered)
        if i == 2:
            (root/'u-boot.bin').write_bytes(altered[128:])
        run = subprocess.run([*check[:2], backup if i else changed, root], capture_output=True)
        require(run.returncode and error.encode() in run.stderr and not run.stdout, error)
        print('PASS rejected:', error)
    cert = root/'leaf.der'
    image = root/'input.bin'
    output = root/'result.fip'
    cmd = [sys.executable, here/'signed_fip.py', backup, 'assemble', image, cert, output]
    leaf = parts[fip.LEAF]
    for label, raw, content in [
            ('old certificate with new BL33', leaf, payload),
            ('invalid signature', leaf[:-1]+bytes([leaf[-1] ^ 1]), parts['bl33']),
            ('unrelated signer', test_cert, payload),
            ('wrong role', parts['trusted_boot'], payload),
            ('truncated DER', leaf[:-5], payload),
            ('unaligned image', leaf, payload[:-1]),
            ('oversized image', leaf, parts['bl33']+bytes(4))]:
        cert.write_bytes(raw)
        image.write_bytes(content)
        run = subprocess.run(cmd, capture_output=True)
        require(run.returncode and b'Rejected:' in run.stderr and not output.exists(), label)
        print('PASS rejected without output:', label)
    cert.write_bytes(leaf)
    image.write_bytes(parts['bl33'])
    subprocess.run(cmd, check=True, capture_output=True)
    require(output.read_bytes() == blob, 'wrong output FIP')
    require(subprocess.run(cmd, capture_output=True).returncode != 0 and
            output.read_bytes() == blob, 'overwrite')
    print('PASS stock CLI and no overwrite')
require(backup.read_bytes() == data, 'reference changed')
