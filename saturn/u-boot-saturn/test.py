# SPDX-License-Identifier: GPL-2.0+
import sys
from pathlib import Path
from unicorn import (Uc, UC_ARCH_MIPS, UC_MODE_MIPS32, UC_MODE_LITTLE_ENDIAN,
                     UC_MEM_WRITE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE)
from unicorn.mips_const import UC_MIPS_REG_PC
m = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 | UC_MODE_LITTLE_ENDIAN)
m.mem_map(0x3000000, 0x400000)
m.mem_write(0x3100000, Path(sys.argv[1]).read_bytes())
m.mem_map(0x12224000, 4096)
output = bytearray()
keys = bytearray(b'version\rbdinfo\rxfi\rxfi\rxfi\rxfi\r')
prompt = b'Saturn-RAM> '

def uart(m, access, addr, size, value, data):
    if access == UC_MEM_WRITE:
        assert addr == 0x12224158, hex(addr)
        output.append(value & 255)
        if output.endswith(prompt) and not keys:
            m.emu_stop()
        return
    if addr == 0x12224160:
        v = 8 if keys and prompt in output else 10
    elif addr == 0x1222415c:
        v = keys.pop(0)
    else:
        raise AssertionError(hex(addr))
    m.mem_write(addr, v.to_bytes(4, 'little'))

m.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, uart, begin=0x12224000, end=0x12224fff)
# First status read returns the opposite (latched) state.
cases = [(0, 0x280, 4096), (0, 0x280, 0), (1, 0x404, 4), (1, 0x404, 0)]
reads = []
for mode, offset, status in cases:
    reads.extend([(0x5c, mode), (offset, status ^ (4 if mode else 4096)),
                  (offset, status)])


def pcs(m, access, addr, size, value, data):
    offset, sample = reads.pop(0)
    assert addr == 0x14005800 + offset and size == 4
    m.mem_write(addr, sample.to_bytes(4, 'little'))


m.mem_map(0x14005000, 4096)
m.hook_add(UC_HOOK_MEM_READ, pcs, begin=0x14005000, end=0x14005fff)
m.mem_protect(0x14005000, 4096, 1)
m.emu_start(0xa3100000, 0, count=20000000)
print(output.decode(errors='replace'))
assert output.count(prompt) == 7 and not reads
assert output.count(b'U-Boot 2024.01') == 2
assert 0xa3300000 <= m.reg_read(UC_MIPS_REG_PC) < 0xa3400000
for mode, _, status in cases:
    name = "SGMII/HSGMII" if mode else "10GBASE-R"
    link = "up" if status else "down"
    line = f"XFI1 port 6 {name} mode={mode:08x} status={status:08x} link={link}"
    assert line.encode() in output
