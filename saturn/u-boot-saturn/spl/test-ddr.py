# SPDX-License-Identifier: GPL-2.0+
"""Run the freestanding MIPS object in an isolated synthetic SRAM/MMIO model."""
from pathlib import Path
from struct import unpack, unpack_from
from unicorn import Uc, UC_ARCH_MIPS, UC_HOOK_CODE, UC_MODE_MIPS32, UC_MODE_LITTLE_ENDIAN
import unicorn.mips_const as reg

OUT = Path(__file__).resolve().parents[1] / 'out/spl'
SYMS = {name: int(addr, 16) for addr, _, name in
        (line.split() for line in (OUT / 'symbols').read_text().splitlines())}
CODE = (OUT / 'ddr-test.bin').read_bytes()
BASE, END = 0x98000000, 0x9801f000
RX = (0x828c, 0x82ac, 0x829c, 0x82bc, 0x8290, 0x82b0, 0x82a0, 0x82c0)
CASES = {
    'symmetric': 0, 'normal': 0, 'retry': 0, 'split': 0, 'wrong_chip': 1, 'strap': 1,
    'revision': 1, 'timer': 2, 'pll': 3, 'unlock': 3, 'late_unlock': 3, 'rzq_timeout': 4,
    'rzq_range': 4, 'zq_timeout': 5, 'zq_error': 5, 'odtp': 5, 'odtn': 5,
    'controller': 6, 'level': 7, 'level_high': 7, 'fifo': 8, 'diag': 8, 'tx': 9,
    'no_edge': 10, 'early_edge': 10, 'narrow': 11, 'unresponsive': 11,
    'verify': 12, 'alias': 13, 'stuck_bit': 13, 'retention': 13,
}


class Board:
    def __init__(self, fault, base=BASE, code=CODE, syms=SYMS):
        self.fault = fault
        self.regs = {0: 0 if fault == 'wrong_chip' else 0x1a17d8f3,
                     0x34: 0 if fault == 'strap' else 2, 0x9014: 0x345678}
        self.trace = []
        self.dram = {}
        self.reads = {}
        self.ticks = 0xfffffff0
        self.rx_active = False
        self.diag_words = []
        self.m = m = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 | UC_MODE_LITTLE_ENDIAN)
        m.mem_map(base & 0x1fffffff, 0x20000)
        m.mem_write(base & 0x1fffffff, code)
        m.mem_map(0x1fc1f000, 4096)
        m.mem_write(0x1fc1fffc, bytes([10 if fault == 'revision' else 12]))
        m.mmio_map(0x1c100000, 0x10000, self.read, None, self.write, None)
        m.mmio_map(0, 0x8000000, self.ram_read, None, self.ram_write, None)
        # Emulate only the Count reads. Execute the real subtraction, wrap and timeout.
        start = syms['delay_us']
        end = min(pc for pc in syms.values() if pc > start)
        for pc in range(start, end, 4):
            inst = unpack_from('<I', code, pc - base)[0]
            if inst & 0xffe0ffff == 0x40004800:
                m.hook_add(UC_HOOK_CODE, self.clock, (inst >> 16) & 31, pc, pc)

    def clock(self, m, pc, size, dest):
        if self.fault != 'timer':
            self.ticks = (self.ticks + 13000000) & 0xffffffff
        m.reg_write(reg.UC_MIPS_REG_0 + dest, self.ticks)
        m.reg_write(reg.UC_MIPS_REG_PC, pc + 4)

    def ram_write(self, m, off, size, value, _):
        assert size == 4 and self.regs[0x860c] == 0x600
        assert self.regs[0x8610] == 0x105ec2c
        if self.fault == 'alias':
            off &= ~0x100000
        self.dram[off] = value

    def ram_read(self, m, off, size, _):
        if self.fault == 'alias':
            off &= ~0x100000
        value = self.dram[off]
        if self.fault == 'stuck_bit':
            return value & ~1
        if self.fault == 'retention' and off == 0x7fffffc:
            return value ^ 1
        return value

    def write(self, m, off, size, value, _):
        assert size == 4 and (off in (0x28, 0x9014) or 0x8000 <= off <= 0x8864)
        self.trace.append((off, value))
        if off in RX and self.regs.get(0x86d0, 0) & 0x7000:
            self.rx_active = True
        if off == 0x8714:
            self.diag_words.append((value, self.regs[0x8718]))
        self.regs[off] = value

    def diagnostic(self):
        r, f = self.regs, self.fault
        if f == 'verify' and 0x8460 in r:
            return 1
        tx = r[0x8014] & 31
        if not (5 <= tx <= 21) or (f == 'tx' and not 9 <= tx <= 11):
            return 1
        if f == 'split' and 12 <= tx <= 16:
            return 1
        for lane in range(2):
            gate = r[0x8244 + 4 * lane] & 127
            if f != 'no_edge' and gate >= (2 if f == 'early_edge' else 7 + lane):
                return 1
        for i, off in enumerate(RX):
            for j in range(4):
                tap = (r[off] >> (j * 8)) & 31
                lo, hi = 5 + i, 25 + j
                if i == 7 and j == 3:
                    if f == 'narrow':
                        lo, hi = 17, 19
                    if f == 'unresponsive':
                        lo, hi = 0, 31
                if not lo <= tap <= hi:
                    return 1
        return 0

    def read(self, m, off, size, _):
        r, f = self.regs, self.fault
        n = self.reads[off] = self.reads.get(off, 0) + 1
        if off == 0x870c:
            assert r[0x8018] == 0x5505545 and r[0x8028] == 0x281d1d
            if f == 'late_unlock' and n > 4:
                return 0
            return int(n >= 3 and f != 'pll' and not (f == 'unlock' and n > 3))
        if off == 0x8388:
            assert r[0x821c] & (1 << 16)
            if f == 'rzq_timeout':
                return 0
            return 41 if f == 'rzq_range' or (f == 'retry' and n <= 2) else 33
        if off == 0x8220:
            assert r[0x821c] & (1 << 24)
            if r[0x8598] == 0x146c36:
                return {'zq_timeout': 0, 'zq_error': 0x80200000,
                        'odtp': 0x881fc000, 'odtn': 0x84000000}.get(f, 0x80088800)
            return 0x80088800
        if off == 0x860c and f == 'controller':
            return 0
        if off == 0x8228:
            if f == 'level_high':
                return 0xff
            pi = r[0x8010]
            return (int(pi >> 16 & 31 >= 3) |
                    (int(f != 'level' and pi >> 24 >= (3 if f == 'symmetric' else 5)) << 8))
        if off == 0x8714 and f != 'fifo':
            return 0
        if off == 0x8600 and f == 'diag' and r[off] == 4:
            return 0
        if off == 0x86dc:
            assert len(self.diag_words) == 44
            return self.diagnostic() << 16
        return r.get(off, 0)

    def run(self):
        m = self.m
        m.reg_write(reg.UC_MIPS_REG_SP, END - 256)
        m.reg_write(reg.UC_MIPS_REG_RA, END)
        m.reg_write(reg.UC_MIPS_REG_A0, BASE + 0x10000)
        m.emu_start(SYMS['saturn_ddr_init'], END, count=4000000)
        assert m.reg_read(reg.UC_MIPS_REG_PC) == END, self.fault
        rc = m.reg_read(reg.UC_MIPS_REG_V0)
        report = unpack('<12I', m.mem_read(0x18010000, 48))
        assert rc == CASES[self.fault], (self.fault, rc, report, self.trace[-6:])
        if rc == 1:
            assert not self.trace
        if rc not in (0, 13):
            assert not self.dram
        if rc in (4, 5):
            assert not self.regs[0x821c] & 0x1010000
        if rc == 7:
            assert not self.regs[0x8224] and not self.regs[0x8390]
        if rc == 13:
            assert report[9] >= 0xa0000000 and report[10] != report[11]
        if not rc:
            assert report[:5] == (16, 0x80088800, 0x80088800, 3, 3 if self.fault == 'symmetric' else 5)
            assert report[5:8] == (8 if self.fault == 'split' else 13, 5, 6)
            assert self.regs[0x9014] == 0x93345678
            assert self.rx_active and len(self.dram) >= 3072
            for i, off in enumerate(RX):
                target = sum(((30 + i + j) // 2) << (8*j) for j in range(4))
                assert self.regs[off] == target
                if i & 2:
                    assert self.regs[{2: 0x844c, 3: 0x845c, 6: 0x8450, 7: 0x8460}[i]] == target
        print(self.fault, 'rc', rc, 'MMIO writes', len(self.trace))


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Tests require assertions')
    for fault in CASES:
        Board(fault).run()
    print(len(CASES), 'MIPS simulations passed')
