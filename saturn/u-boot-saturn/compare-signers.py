# SPDX-License-Identifier: GPL-2.0+
"""Compare the public signing identities in three known stock backups, offline."""
import argparse
from hashlib import sha256
from itertools import combinations
import json
from pathlib import Path
from struct import unpack_from

from signed_fip import STOCK, certificate, read_file, spki, verify
from ssb import UUIDS, parse_fip, require

REFERENCES = {
    'Nokia': STOCK,
    'LTF7263': '260f94bb92a985612d52ed254cc1eff8e121de9e73ebd5676ff9d036b0652067',
    'XE99S': 'ecb678921edbab32616dd0c2e6c1722815ff8b7fd54bda93ce97fc0283770b63',
}


def inventory(path, digest):
    data = read_file(path, 4 << 20)
    require(sha256(data).hexdigest() == digest, 'unexpected backup: ' + str(path))
    copies = []
    for offset in (1024, 1152):
        first, last = unpack_from('<QQ', data, offset + 32)
        blob, entries = parse_fip(data[first*512:(last+1)*512])
        copies.append(blob)
    require(copies[0] == copies[1], 'different FIP copies')
    parts = {k: blob[e['offset']:e['offset']+e['size']] for k, e in entries.items()}
    verify(parts)
    certs, keys = {}, set()
    for role in list(UUIDS)[2:]:
        c = certificate(parts[role])
        key = spki(c)
        keys.add(key)
        certs[role] = dict(der_sha256=entries[role]['sha256'],
                           spki_sha256=sha256(key).hexdigest(),
                           signature_oid=c.signature_algorithm_oid.dotted_string,
                           rsa_bits=c.public_key().key_size,
                           critical_oids=sorted(e.oid.dotted_string for e in c.extensions
                                                if e.critical))
    return dict(mtd0_sha256=digest, distinct_keys=len(keys), certificates=certs), keys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in REFERENCES:
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    reports, keys = {}, {}
    for name, digest in REFERENCES.items():
        reports[name], keys[name] = inventory(getattr(args, name), digest)
    common = {a + '/' + b: sorted(sha256(k).hexdigest() for k in keys[a] & keys[b])
              for a, b in combinations(keys, 2)}
    print(json.dumps(dict(images=reports, shared_spki_sha256=common), indent=2))


if __name__ == '__main__':
    main()
