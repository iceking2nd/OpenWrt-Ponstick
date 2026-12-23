# SPDX-License-Identifier: GPL-2.0+
"""Execute the linked SRAM image including assembly entry and fatal exception path."""
from pathlib import Path
import runpy
from struct import unpack, unpack_from
from unicorn import UC_HOOK_CODE
import unicorn.mips_const as reg

DDR = runpy.run_path(str(Path(__file__).with_name('test-ddr.py')))
OUT = DDR['OUT']
SYMS = {name: int(addr, 16) for addr, _, name in
        (line.split() for line in (OUT / 'sram.symbols').read_text().splitlines())}
BASE = SYMS['_start']
IMAGE = (OUT / 'sram-test.bin').read_bytes()
MASK = 0x1fffffff
ARG = 0x1234abcd
CASES = {
    'normal': (5, 0), 'memory_first': (5, 0), 'wrong_chip': (1, 256),
    'strap': (1, 256), 'revision': (1, 256), 'uart': (2, 257),
    'selftest': (2, 258), 'clock_busy': (3, 259), 'stack': (4, 260),
    'timer': (4, 2), 'pll': (4, 3), 'zq_error': (4, 5), 'narrow': (4, 11),
    'alias': (4, 13), 'exception': (4, 261), 'nested': (4, 261)
}


class Boot(DDR['Board']):
    def __init__(self, fault, image=IMAGE, symbols=SYMS):
        self.symbols = symbols
        super().__init__(fault, BASE, image, symbols)
        m = self.m
        self.regs.update({0x40: 0 if fault == 'selftest' else 511,
                          0x158: 0 if fault == 'memory_first' else 0xf80000})
        self.serial = bytearray()
        self.config = []
        self.clocks = []
        self.injected = False
        m.mem_write(self.symbols['__bss_start'] & MASK,
                    b'\xa5' * (self.symbols['__bss_end'] - self.symbols['__bss_start']))
        m.mmio_map(0x12224000, 4096, self.uart_read, None, self.uart_write, None)
        # Failure injection redirects execution to the exported SRAM handler.
        # Mock CP0 exception registers only, not the handler or its stack switch.
        if fault in ('exception', 'nested', 'stack'):
            addr = self.symbols['saturn_ddr_init']
            m.hook_add(UC_HOOK_CODE, self.inject, None, addr, addr)
        if fault == 'nested':
            addr = self.symbols['spl_dump']
            m.hook_add(UC_HOOK_CODE, self.inject, None, addr, addr)
        for pc in range(self.symbols['spl_exception'], self.symbols['spl_halt'], 4):
            ins = unpack_from('<I', image, pc - BASE)[0]
            if ins & 0xffe00000 == 0x40000000:
                m.hook_add(UC_HOOK_CODE, self.cp0, ins, pc, pc)

    def cp0(self, m, pc, size, ins):
        fields = {12: 0x10000000, 13: 0x80000014, 14: 0x98055abc, 8: 0xdeadbeef}
        m.reg_write(reg.UC_MIPS_REG_0 + ((ins >> 16) & 31), fields[(ins >> 11) & 31])
        m.reg_write(reg.UC_MIPS_REG_PC, pc + 4)

    def inject(self, m, pc, size, _):
        if self.fault == 'stack':
            m.mem_write(self.symbols['__stack_guard'] & MASK, bytes(4))
            return
        m.reg_write(reg.UC_MIPS_REG_SP, 0 if self.injected else 0xbad00000)
        m.reg_write(reg.UC_MIPS_REG_RA, 0x98055678)
        m.reg_write(reg.UC_MIPS_REG_PC, self.symbols['spl_exception'])
        self.injected = True

    def uart_read(self, m, off, size, _):
        assert off == 0x160 and size == 4
        return 4 if self.fault == 'uart' else 8

    def uart_write(self, m, off, size, v, _):
        assert size == 4
        if off == 0x158:
            assert self.config == [(0x148, 0x43de3), (0x150, 542)]
            self.serial.append(v)
        else:
            self.config.append((off, v))

    def read(self, m, off, size, _):
        if off == 0x9030:
            assert self.clocks[-1] == (0x902c, 1)
            self.reads[off] = self.reads.get(off, 0) + 1
            return 0x700 if self.fault == 'clock_busy' or self.reads[off] <= 2 else 0
        return super().read(m, off, size, _)

    def write(self, m, off, size, value, _):
        if off in (0x9010, 0x9028, 0x902c) or (off == 0x9014 and value == 0xa87e0800):
            self.clocks.append((off, value))
            self.regs[off] = value
        else:
            super().write(m, off, size, value, _)

    def execute(self):
        m = self.m
        m.reg_write(reg.UC_MIPS_REG_A0, ARG)
        m.reg_write(reg.UC_MIPS_REG_SP, 0xdeadbeef)
        m.emu_start(BASE, SYMS['spl_halt'], count=5000000)
        return m.reg_read(reg.UC_MIPS_REG_PC)

    def run(self):
        m = self.m
        assert self.execute() == SYMS['spl_halt'], self.fault
        log = unpack('<20I', m.mem_read(SYMS['spl_log'] & MASK, 80))
        assert log[0] == 0x53504c31 and log[4] == ARG
        assert log[1:3] == CASES[self.fault], (self.fault, log, self.serial)
        if log[1] == 1:
            assert not self.config and not self.trace
        if log[1] <= 2:
            assert not self.clocks
        else:
            assert self.clocks == [(0x9010, 0x07870000), (0x9014, 0xa87e0800),
                                   (0x9028, 0x41ff0404), (0x902c, 1)]
        if log[1] < 4:
            assert not self.dram
        if self.fault == 'clock_busy':
            assert log[7] == 0x700 and self.reads[0x9030] == 10000
        if self.injected:
            frame = unpack('<7I', m.mem_read(SYMS['spl_fault'] & MASK, 28))
            assert frame == (1, 0xbad00000, 0x98055678, 0x10000000,
                             0x80000014, 0x98055abc, 0xdeadbeef)
            if self.fault == 'exception':
                assert b'EXC code=00000005' in self.serial and b'badva=deadbeef' in self.serial
        if not log[2]:
            assert log[8] == 16 and log[16] == 14 and self.reads[0x9030] == 3
            assert self.serial.endswith(b'SPL READY\r\n')
            assert (self.serial.index(b'DDR3') < self.serial.index(b'CPU')) == (self.fault == 'memory_first')
            print(self.serial.decode().strip())
        else:
            assert b'SPL READY' not in self.serial
        print(self.fault, 'stage', log[1], 'rc', log[2])


class Timer(Boot):
    def clock(self, m, pc, size, dest):
        self.samples += 1
        m.reg_write(reg.UC_MIPS_REG_0 + dest, next(self.values))
        m.reg_write(reg.UC_MIPS_REG_PC, pc + 4)

    def check(self):
        # A 10 us request across Count rollover must wait for exactly 5000 ticks.
        self.samples = 0
        self.values = iter([0xfffffff0, 0, 4983, 4984])
        self.m.reg_write(reg.UC_MIPS_REG_A0, 10)
        self.m.reg_write(reg.UC_MIPS_REG_RA, SYMS['spl_halt'])
        self.m.emu_start(SYMS['delay_us'], SYMS['spl_halt'], count=500)
        assert self.m.reg_read(reg.UC_MIPS_REG_PC) == SYMS['spl_halt']
        assert self.m.reg_read(reg.UC_MIPS_REG_V0) == 0 and self.samples == 4
        print('Count scale and rollover passed')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Tests require assertions')
    assert BASE == 0x98055000 and SYMS['__stack_top'] == 0x98071200
    Timer('normal').check()
    for case in CASES:
        Boot(case).run()
    print(len(CASES), 'SRAM scenarios passed')
