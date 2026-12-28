#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0+
"""Nokia Saturn (XS-010S-Q / XS-010X-Q) password calculator.

Calculates from a 12-character GPON Serial Number (e.g. ALCLFD690DE9):
  1. ONTUSER password (HMAC-MD5)    — XS-010S-Q, XS-010X-Q <= 3FE49337BOCK17
  2. ONTUSER password (HMAC-SHA256) — XS-010X-Q >= 3FE49337BOCK28
  3. Stock U-Boot interrupt password (HMAC-MD5, "<SN>-ont")

Reference: https://hack-gpon.org/xgs/ont-nokia-xs-010x-q/
"""

import hashlib
import hmac
import sys

MD5_KEY = bytes.fromhex("01030a1013051764c8061419b49d0500")
MD5_ALPHABET = "2345679abcdefghijkmnpqrstuvwxyzACDEFGHJKLMNPQRSTUVWXYZ"

SHA256_KEY = bytes.fromhex(
    "02c80b18178007551b3b294f20bdbc06034f751d13421c77dd1352bf404d192e"
)
SHA256_ALPHABET = "ACDEFGHJKLMNPQRSTUVWXYZ2345679abcdefghijkmnpqrstuvwxyz"


def normalize_sn(sn: str) -> str:
    """Nokia mfginfo stores 4-char uppercase vendor prefix + 8-char lowercase hex."""
    sn = sn.strip()
    if len(sn) == 12:
        return sn[:4].upper() + sn[4:].lower()
    return sn


def calc_hmac_md5(sn: str, suffix: str) -> str:
    msg = f"{sn}-{suffix}".encode("ascii") if suffix else sn.encode("ascii")
    digest = hmac.new(MD5_KEY, msg, hashlib.md5).digest()
    return "".join(MD5_ALPHABET[b % len(MD5_ALPHABET)] for b in digest)


def calc_hmac_sha256(sn: str, suffix: str) -> str:
    msg = f"{sn}-{suffix}".encode("ascii") if suffix else sn.encode("ascii")
    digest = hmac.new(SHA256_KEY, msg, hashlib.sha256).digest()
    return "".join(SHA256_ALPHABET[b % len(SHA256_ALPHABET)] for b in digest[:16])


def show_for_sn(raw_sn: str) -> None:
    raw_sn = raw_sn.strip()
    if not raw_sn:
        return
    norm = normalize_sn(raw_sn)
    print(f"GPON SN: {raw_sn} (normalized: {norm})")
    print(f"  ONTUSER (HMAC-MD5,  XS-010S-Q / <= BOCK17) : {calc_hmac_md5(norm, 'ONTUSER')}")
    print(f"  ONTUSER (HMAC-SHA256, >= BOCK28)           : {calc_hmac_sha256(norm, 'ONTUSER')}")
    print(f"  U-Boot  (HMAC-MD5,  <SN>-ont)              : {calc_hmac_md5(norm, 'ont')}")
    if raw_sn != norm:
        print(f"  [raw-case fallback] ONTUSER (HMAC-MD5)     : {calc_hmac_md5(raw_sn, 'ONTUSER')}")
        print(f"  [raw-case fallback] U-Boot  (HMAC-MD5)     : {calc_hmac_md5(raw_sn, 'ont')}")


def main() -> None:
    if len(sys.argv) > 1:
        for arg in sys.argv[1:]:
            show_for_sn(arg)
    else:
        try:
            sn = input("Enter GPON SN / 请输入光猫棒 SN (e.g. ALCLFD690DE9): ").strip()
        except EOFError:
            return
        show_for_sn(sn)


if __name__ == "__main__":
    main()
