# SPDX-License-Identifier: GPL-2.0+
"""Big-endian PRX126 RAM console and independent, simulated 4Kec handoff."""
from pathlib import Path
import struct
from unicorn import (Uc, UC_ARCH_MIPS, UC_MODE_MIPS32, UC_MODE_BIG_ENDIAN,
                     UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_HOOK_CODE, UC_MEM_WRITE, UC_PROT_READ)
import unicorn.mips_const as regs

out = Path(__file__).resolve().parent / 'out'
image = (out / 'u-boot.bin').read_bytes()
core = (out / 'bootcore.uimg').read_bytes()


def machine():
    return Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 | UC_MODE_BIG_ENDIAN)


def console(profile, cfg, wanted, parent=True, damaged=False, staged=True):
    m = machine()
    m.mem_map(0x3000000, 0x400000)
    m.mem_write(0x3100000, image)
    if staged:
        m.mem_map(0x2800000, 0x800000, UC_PROT_READ)
        blob = bytearray(core)
        if damaged:
            blob[-1] ^= 1
        m.mem_write(0x2800000, bytes(blob))
    m.mem_map(0x16200000, 4096, UC_PROT_READ)
    m.mem_write(0x16200064, struct.pack('>III', *cfg))
    m.mem_map(0x16380000, 4096)
    if parent:
        m.mem_map(0x6000000, 4096)
    saved = {getattr(regs, 'UC_MIPS_REG_' + name): 0x86000100 + i * 8
             for i, name in enumerate('S0 S1 S2 S3 S4 S5 S6 S7 K0 K1 GP SP FP RA'.split())}
    if parent:
        for reg, value in saved.items():
            m.reg_write(reg, value)
    commands = iter(['version', 'bdinfo', 'ddrinfo'] + (['bcinfo'] if staged else []) + ['back'])
    stream, output = bytearray(), bytearray()
    prompt = b'PRX126-RAM> '

    def uart(m, access, addr, size, val, data):
        assert size == 4
        if access == UC_MEM_WRITE:
            assert addr == 0x16380020
            output.append(val & 255)
            if output.endswith(prompt):
                cmd = next(commands, None)
                if cmd:
                    stream.extend(cmd.encode() + b'\r')
                else:
                    m.emu_stop()
            return
        if addr == 0x16380048:
            val = min(16, len(stream))
        else:
            assert addr == 0x16380024
            val = stream.pop(0)
        m.mem_write(addr, val.to_bytes(4, 'big'))

    m.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, uart,
               begin=0x16380000, end=0x16380fff)
    target = saved[regs.UC_MIPS_REG_RA]
    try:
        m.emu_start(0xa3100000, target, count=20000000)
    finally:
        print(profile, hex(m.reg_read(regs.UC_MIPS_REG_PC)), output.decode(errors='replace')[-315:])
    assert output.count(b'U-Boot 2024.01') == 2 and b'relocaddr' in output
    assert wanted in output
    assert (b"DDR matches SFP target" in output) == (profile == "SFP")
    assert (b"DDR differs from SFP target" in output) == (profile == "EVA")
    if staged:
        assert (b'Invalid uncompressed' if damaged else b'Bootcore CRC OK') in output
    if parent:
        assert m.reg_read(regs.UC_MIPS_REG_PC) == target
        assert all(m.reg_read(reg) == v for reg, v in saved.items())
        assert m.reg_read(regs.UC_MIPS_REG_V0) == 0
    else:
        assert b'Invalid parent context' in output and output.endswith(prompt)


def bootcore():
    # Model only the result of the vendor load_os handoff. Never run the
    # vendor binary or transfer its MMIO writes to a physical device.
    m = machine()
    m.mem_map(0x08000000, 0x20000)
    m.mem_write(0x08000000, core[64:])
    m.mem_map(0x14900000, 4096, UC_PROT_READ)
    m.mem_write(0x149001d4, struct.pack('>I', 0xfe003e00))
    accesses = []
    for base in (0x16000000, 0x18000000):
        m.mem_map(base, 0x100000)
        m.hook_add(UC_HOOK_MEM_WRITE, lambda u, a, addr, size, v, d: accesses.append(addr),
                   begin=base, end=base+0xfffff)
    wait = 0x88000000 + core[64:].index(bytes.fromhex('42000020'))
    reached = []
    def park(cpu, addr, size, data):
        reached.append(addr)
        cpu.emu_stop()
    m.hook_add(UC_HOOK_CODE, park, begin=wait, end=wait)
    m.emu_start(0x88000000, 0, count=50000)
    assert reached == [wait]
    assert m.reg_read(regs.UC_MIPS_REG_SP) == 0xa8010000
    assert {a >> 24 for a in accesses} == {0x16, 0x18}
    print('Bootcore reached WAIT', hex(wait), 'simulated SSX writes', len(accesses))


if __name__ == '__main__':
    # SFP CFG0 is inherited. Simulate an enabled integer PLL, not a board measurement.
    console('SFP', (0x50000001, 0x01000002, 0x10040023), b'466.667 MHz')
    # Direct entry without a parent stack, environment, NAND or Bootcore buffer.
    console('SFP', (0x50000001, 0x01000002, 0x10040023), b'466.667 MHz',
            parent=False, staged=False)
    console('EVA', (0x50000001, 0x01000001, 0x10040014), b'400.000 MHz')
    console('unset', (0, 0, 0), b'rate unknown', parent=False, damaged=True)
    bootcore()
