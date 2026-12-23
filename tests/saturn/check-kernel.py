#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Check the Saturn build tree and the actual MIPS uImage before staging."""
import argparse
import lzma
from pathlib import Path
import struct
import zlib

root = Path(__file__).resolve().parents[2]
parser = argparse.ArgumentParser()
parser.add_argument("linux", type=Path, help="prepared kernel tree with System.map")
parser.add_argument("image", type=Path, help="Saturn kernel-uImage.bin")
args = parser.parse_args()

src = root / "target/linux/cortina/files-6.18"
for path in src.rglob("*"):
    if path.is_file():
        built = args.linux / path.relative_to(src)
        if not built.is_file() or built.read_bytes() != path.read_bytes():
            parser.error(f"kernel source differs from {path}: {built}")

image = args.image.read_bytes()
if len(image) < 64:
    parser.error("truncated uImage")
magic, hcrc, _, size, load, entry, dcrc = struct.unpack_from(">7I", image)
if magic != 0x27051956 or zlib.crc32(image[:4] + bytes(4) + image[8:64]) != hcrc:
    parser.error("bad uImage header")
payload = image[64:64 + size]
if len(payload) != size or zlib.crc32(payload) != dcrc:
    parser.error("bad uImage payload")
kernel = lzma.decompress(payload)
symbols = {}
for line in (args.linux / "System.map").read_text().splitlines():
    addr, _, name, *_ = line.split()
    symbols.setdefault(name, []).append(int(addr, 16))
if entry not in symbols["kernel_entry"] or load not in symbols["_text"]:
    parser.error("image does not match System.map")

# Check the early boot call site, not the unrelated WDT stop in restart().
# GCC for MIPS-I passes value 0 in a0 and the WDT address in a1.
offset = symbols["plat_mem_setup"][0] - load
words = struct.unpack_from("<32I", kernel, offset)
for i, insn in enumerate(words[:-1]):
    if insn >> 26 != 3:
        continue
    target = ((load + offset + i * 4 + 4) & 0xf0000000) | ((insn & 0x3ffffff) << 2)
    if target not in symbols["writel"]:
        continue
    window = words[max(0, i - 6):i + 2]
    if (0x3c05b222 in window and 0x24a5401c in window and
            window.index(0x3c05b222) < window.index(0x24a5401c) and 0x00002025 in window):
        print(f"Saturn plat_mem_setup WDT stop verified at {load + offset + i * 4:#x}")
        break
else:
    parser.error("expected early WDT stop not found; inspect plat_mem_setup disassembly")
