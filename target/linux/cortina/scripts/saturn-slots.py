#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Turn the generic recovery uImage into two slot-bound upgrade kernels."""
import hashlib
import io
import lzma
from pathlib import Path
import struct
import subprocess
import sys
import tarfile
import tempfile
import zlib

block = 131072
marker = b"SATURN_MTDROOT=?"
image, encoder = sys.argv[1:]


def padded(data, limit):
    if not 0 < len(data) <= limit:
        raise ValueError("Saturn partition limit exceeded")
    return data + bytes(-len(data) % block)


with tarfile.open(image) as archive:
    prefixes = sorted({
        m.name.split("/", 1)[0]
        for m in archive.getmembers()
        if m.name.startswith("sysupgrade-") and "/" in m.name
    })
    if len(prefixes) != 1:
        raise ValueError(f"expected one sysupgrade-<board> prefix, got {prefixes}")
    prefix = prefixes[0] + "/"
    board = prefixes[0].removeprefix("sysupgrade-")
    kernel = archive.extractfile(prefix + "kernel").read()
    root = archive.extractfile(prefix + "root").read()
header = bytearray(kernel[:64])
payload = kernel[64:]
magic, crc, timestamp, size, load, entry, checksum = struct.unpack_from(">7I", header)
header[4:8] = bytes(4)
if (magic != 0x27051956 or zlib.crc32(header) != crc or size != len(payload)
        or zlib.crc32(payload) != checksum or header[28:32] != bytes([5, 5, 2, 3])
        or load != 0x80010000 or not load <= entry < 0x81000000):
    raise ValueError("invalid MIPS uImage")
fs_marker = b"SATURN_ROOTFS=?"
if root[1024:1028] == bytes.fromhex("e2e1f5e0"):
    if root[1036] != 12 or struct.unpack_from("<I", root, 1060)[0] * 4096 != len(root):
        raise ValueError("invalid EROFS size")
    fs_type = b"E"
elif root[:4] == b"hsqs" and 96 <= struct.unpack_from("<Q", root, 40)[0] <= len(root):
    fs_type = b"S"
else:
    raise ValueError("invalid root filesystem")
raw = lzma.decompress(payload)
if raw.count(marker) != 1 or raw.count(fs_marker) != 1:
    raise ValueError("expected one Saturn root selector")


def slot_kernel(slot, digit):
    stamped = raw.replace(marker, marker[:-1] + digit)
    stamped = stamped.replace(fs_marker, fs_marker[:-1] + fs_type)
    with tempfile.TemporaryDirectory() as tmp:
        src, dst = Path(tmp, "kernel"), Path(tmp, "kernel.lzma")
        src.write_bytes(stamped)
        subprocess.run([encoder, "e", src, "-lc1", "-lp2", "-pb2", dst], check=True)
        data = dst.read_bytes()
    if lzma.decompress(data) != stamped:
        raise ValueError("kernel compression failed")
    h = header.copy()
    h[32:] = f"Saturn-{slot} mtdblock{digit.decode()}".encode().ljust(32, b"\0")
    if fs_type == b"E":
        h[50:56] = b" erofs"
    struct.pack_into(">I", h, 12, len(data))
    struct.pack_into(">I", h, 24, zlib.crc32(data))
    struct.pack_into(">I", h, 4, zlib.crc32(h))
    return padded(h + data, 6 << 20)


# Preserve the recovery copies stored from +16 MiB onwards in RootfsB.
members = {"kernelA": slot_kernel("A", b"4"), "kernelB": slot_kernel("B", b"7"),
           "root": padded(root, 16 << 20)}
control = f"BOARD={board}\nSATURN_AB=1\n"
for name, data in members.items():
    control += f"{name} {len(data)} {hashlib.sha256(data).hexdigest()}\n"
with tarfile.open(image, "w", format=tarfile.USTAR_FORMAT) as archive:
    for name, data in {"CONTROL": control.encode(), **members}.items():
        info = tarfile.TarInfo(prefix + name)
        info.mtime = timestamp
        info.size = len(data)
        archive.addfile(info, io.BytesIO(data))
