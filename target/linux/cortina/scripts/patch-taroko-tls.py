#!/usr/bin/env python3
"""
Rewrite MIPS32R2 `rdhwr $rt, $29` (0x7c00e83b | rt<<16) to Realtek Taroko
`mflxc0 $rt, $8` (0x40604000 | rt<<16) strictly inside executable ELF sections
(SHF_EXECINSTR) of 32-bit little-endian MIPS binaries.
"""
import os, struct, sys

SHF_EXECINSTR = 0x4

def patch_elf(path):
    with open(path, "rb") as f:
        data = bytearray(f.read())
    if len(data) < 52 or data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        return 0
    e_shoff = struct.unpack_from("<I", data, 32)[0]
    e_shentsize, e_shnum = struct.unpack_from("<HH", data, 46)
    if e_shoff == 0 or e_shnum == 0:
        return 0
    count = 0
    for idx in range(e_shnum):
        off = e_shoff + idx * e_shentsize
        if off + 40 > len(data):
            break
        sh_type, sh_flags, _, sh_offset, sh_size = struct.unpack_from("<IIIII", data, off + 4)
        if not (sh_flags & SHF_EXECINSTR) or sh_type == 8:
            continue
        end = min(len(data), sh_offset + sh_size)
        for pos in range(sh_offset, end - 3, 4):
            w = struct.unpack_from("<I", data, pos)[0]
            if (w & 0xffe0ffff) == 0x7c00e83b:
                rt = (w >> 16) & 0x1f
                struct.pack_into("<I", data, pos, 0x40604000 | (rt << 16))
                count += 1
    if count:
        with open(path, "wb") as f:
            f.write(data)
    return count

def main():
    root = sys.argv[1]
    total_insns = 0
    total_files = 0
    for dirpath, _, filenames in os.walk(root):
        for fn in filenames:
            p = os.path.join(dirpath, fn)
            if os.path.islink(p) or not os.path.isfile(p):
                continue
            if "/lib/modules/saturn/" in p or fn in ("libca-sdk.so", "libca-plat-user.so"):
                continue
            c = patch_elf(p)
            if c:
                total_files += 1
                total_insns += c
    print(f"patch-taroko-tls: patched {total_insns} instructions across {total_files} ELF files")

if __name__ == "__main__":
    main()
