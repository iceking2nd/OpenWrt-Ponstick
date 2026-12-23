# SPDX-License-Identifier: GPL-2.0+
"""Identify PRX126 firmware in a local raw 1 MiB NAND backup. Read only."""
import lzma
from pathlib import Path
import re
import struct
import sys
import zlib


def inspect(path):
    if path.stat().st_size != 0x100000:
        raise ValueError("expected 1 MiB mtd0")
    raw = path.read_bytes()
    h = raw[0xf800:0xf840]
    magic, hcrc, _, size, load, entry, dcrc = struct.unpack(">7I", h[:28])
    if magic != 0x27051956 or h[29:32] != bytes([5, 5, 3]):
        raise ValueError("expected MIPS LZMA firmware at 0xf800")
    if zlib.crc32(h[:4] + bytes(4) + h[8:]) != hcrc:
        raise ValueError("bad uImage header CRC")
    data = raw[0xf840:0xf840 + size]
    if len(data) != size or zlib.crc32(data) != dcrc:
        raise ValueError("bad uImage payload CRC")
    # These images specify a decoded length and omit the end marker.
    n = int.from_bytes(data[5:13], "little")
    if data[:5] != bytes.fromhex("5d00008000") or not 0 < n <= 4194304:
        raise ValueError("unexpected LZMA parameters")
    stream = lzma.LZMADecompressor(format=lzma.FORMAT_RAW, filters=[
        dict(id=lzma.FILTER_LZMA1, dict_size=8388608, lc=3, lp=0, pb=2)])
    code = stream.decompress(data[13:], max_length=n)
    version = re.search(rb'U-Boot 20[ -~]{1,120}', code)
    board = re.search(rb'prx126-(?:sfp|eva)-qspi-nand[\w.-]*', code)
    if len(code) != n or not version or not board:
        raise ValueError("incomplete or unknown PRX126 build")
    print(path.name, version[0].decode(), board[0].decode(),
          f"load={load:#x} entry={entry:#x} bytes={n} CRCs OK")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit("usage: python3 check-prx126.py mtd0.bin [...]")
    for filename in sys.argv[1:]:
        inspect(Path(filename))
