# SPDX-License-Identifier: GPL-2.0+
"""Compare the Nokia loader-facing ABI and early QSPI sequence, offline only."""
import argparse
from pathlib import Path
import runpy
from struct import pack, unpack
import sys
from unicorn import UC_HOOK_CODE
import unicorn.mips_const as r

from stock_sim import Stock, SYMS, MASK, base
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
stock = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'analyze-bl2-hardware.py'))
BLOCK = bytes(range(16))
PTR = SYMS['__args_base']


def reference(code):
    # Independent replay of the original BL2 entry. Poison the exact clear
    # range and both neighbors; stop at the first platform function.
    ref = stock['Model'](code, strap=1)
    m = ref.m
    m.mem_write(0x180711fc, b'\xa5' * 0x2a18)
    ref.run(stock['BASE'], PTR, stop=0x98055238)
    assert m.reg_read(r.UC_MIPS_REG_A0) == PTR
    assert m.reg_read(r.UC_MIPS_REG_SP) == SYMS['__stack_top']
    assert m.mem_read(0x180711fc, 0x2a18) == b'\xa5'*4 + bytes(0x2a10) + b'\xa5'*4
    assert stock['BASE'] + len(code) == SYMS['__stack_guard']

    # Use the platform path with DDR deferred. Stop immediately after the
    # stock 16-byte copy. No ROM bytes or real arguments are available.
    ref = stock['Model'](code, strap=1)
    for page in (0x1403a000, 0x1401c000, 0x1401d000):
        ref.m.mem_map(page, 4096)
    ref.regs.update({stock['GLB'] + 0x40: 511, stock['GLB'] + 0x158: 0xf80000})
    ref.m.mem_write(PTR & MASK, BLOCK)
    ref.run(stock['BASE'], PTR, stop=0x9805533c)
    assert ref.m.mem_read(0x18071338, 16) == BLOCK
    print('BL2 entry SP, zero range and opaque a0 copy matched')

    # Run the original device probe up to its first ID interpretation.
    ref = stock['Model'](code, strap=1)
    ctx = 0x98073be8
    ref.m.mem_write(ctx & MASK, pack('<I', stock['QSPI']))
    ref.regs[stock['QSPI'] + 0x3c] = 0x12c200
    ref.run(0x98062b50, ctx, stop=0x98062c70)
    assert ref.delays == [1000]
    return [(addr-stock['QSPI'], value) for addr, value in ref.events]


def entry(arg, copied, images):
    image, syms = images
    board = base['Boot']('normal', image, syms)
    m = board.m
    assert syms['__image_end'] == syms['_start'] + len(image)
    assert syms['__bss_end'] <= syms['__fault_guard'] < syms['__fault_top'] <= PTR
    assert syms['__args_end'] <= syms['__stack_guard'] < syms['__stack_top']
    initial = (arg, 0x10203040, 0xfedcba98, 0x11223344, 0xdeadbeef, 0x12345678, 0x98765432)
    for register, value in zip((r.UC_MIPS_REG_A0, r.UC_MIPS_REG_A1, r.UC_MIPS_REG_A2,
                                r.UC_MIPS_REG_A3, r.UC_MIPS_REG_SP, r.UC_MIPS_REG_GP,
                                r.UC_MIPS_REG_RA), initial):
        m.reg_write(register, value)
    # The incoming sp is deliberately invalid. Only the local stack may be used.
    args = bytearray([0xa5]*512)
    if copied:
        off = (arg & MASK) - (PTR & MASK)
        args[off:off+16] = BLOCK
    m.mem_write(PTR & MASK, bytes(args))
    m.mem_write(syms['__stack_top'] & MASK, b'\x55'*64)
    m.emu_start(syms['_start'], syms['spl_ready'], count=5000000)
    assert m.reg_read(r.UC_MIPS_REG_PC) == syms['spl_ready']
    buf = m.mem_read(syms['spl_incoming'] & MASK, 56)
    assert unpack('<7I', buf[:28]) == initial
    assert unpack('<I', buf[36:40])[0] == (16 if copied else 0)
    assert buf[40:] == (BLOCK if copied else bytes(16))
    assert m.mem_read(PTR & MASK, 512) == args
    assert m.mem_read(syms['__stack_top'] & MASK, 64) == b'\x55'*64
    assert m.mem_read(syms['_start'] & MASK, len(image)) == image


def compare(path):
    _, _, code = stock['reviewed_bl2'](path)
    expected = reference(code)
    for arg, copied in [(PTR, True), (PTR+1, True), (PTR+496, True),
                        (PTR+0x20000000, True), (PTR-1, False), (PTR+497, False),
                        (0, False), (0xffffffff, False), (0xb2223000, False)]:
        entry(arg, copied, (base['IMAGE'], base['SYMS']))
    print('9 entry boundary cases passed')
    sim = Stock(path.read_bytes())
    # End after READ ID with a synthetic config error, before any page read.
    sim.fault = 'config'
    assert sim.run() == 0x203 and not sim.pages
    assert sim.cold_trace == expected, (sim.cold_trace, expected)
    print(len(expected), 'ordered QSPI writes matched up to READ ID')
    for name in ('__stack_guard', '__fault_guard'):
        board = base['Boot']('normal')
        pc = base['SYMS']['saturn_ddr_init']
        board.m.hook_add(UC_HOOK_CODE, lambda m, p, n, addr: m.mem_write(addr, bytes(4)),
                         base['SYMS'][name] & MASK, pc, pc)
        assert board.execute() == base['SYMS']['spl_halt']
        assert b'rc=00000104' in board.serial
    print('both stack guards detected corruption')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Tests require assertions')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    compare(parser.parse_args().backup)
