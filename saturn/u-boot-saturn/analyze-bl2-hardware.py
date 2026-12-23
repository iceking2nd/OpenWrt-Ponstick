# SPDX-License-Identifier: GPL-2.0+
"""Offline, version-pinned peripheral observations. No device access or boot images."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
from struct import pack
from unicorn import Uc, UC_ARCH_MIPS, UC_MODE_MIPS32, UC_MODE_LITTLE_ENDIAN, UC_HOOK_CODE
import unicorn.mips_const as reg
from ssb import inspect, require

BASE = 0x98055000
GLOBALS = 0x98070000
GLB = 0xbc100000
UART = 0xb2224148
QSPI = 0xb2223000
STOP = 0x9807f000
CHIP = 0x1a17d8f3


class Model:
    def __init__(self, code, strap=0, revision=12):
        m = self.m = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 | UC_MODE_LITTLE_ENDIAN)
        m.mem_map(0x18055000, 0x2b000)
        m.mem_write(BASE & 0x1fffffff, code)
        m.mem_map(0x1fc1f000, 4096)
        m.mem_write(0x1fc1fffc, bytes([revision]))
        self.regs = {GLB: CHIP, GLB+0x34: strap << 1}
        self.stuck = False
        self.events = []
        self.delays = []
        for addr, length in [(GLB, 0x10000), (QSPI, 0x2000)]:
            m.mmio_map(addr & 0x1fffffff, length, self.read, addr, self.write, addr)
        # Omit console output and model delay requests without simulating elapsed time.
        for pc in [0x98068700, 0x98068a8c, 0x9806b0c0, 0x9806b128]:
            m.hook_add(UC_HOOK_CODE, self.service, begin=pc, end=pc)

    def service(self, m, pc, size, _):
        if pc in (0x9806b0c0, 0x9806b128):
            self.delays.append(m.reg_read(reg.UC_MIPS_REG_A0))
        m.reg_write(reg.UC_MIPS_REG_PC, m.reg_read(reg.UC_MIPS_REG_RA))

    def read(self, m, off, size, base):
        return self.regs.get(base+off, 0)

    def write(self, m, off, size, value, base):
        addr = base + off
        self.events.append((addr, value))
        self.regs[addr] = value
        if addr == QSPI+16 and value & 2 and not self.stuck:
            # Immediate completion and status "ready" in an empty register model.
            self.regs[addr] = 0

    def run(self, pc, *args, stop=STOP):
        m = self.m
        m.reg_write(reg.UC_MIPS_REG_RA, STOP)
        m.reg_write(reg.UC_MIPS_REG_SP, STOP-256)
        for i, arg in enumerate(args):
            m.reg_write(reg.UC_MIPS_REG_A0+i, arg)
        if stop != STOP:
            m.hook_add(UC_HOOK_CODE, lambda cpu, *_: cpu.emu_stop(), begin=stop, end=stop)
        m.emu_start(pc, STOP, count=30000)
        require(m.reg_read(reg.UC_MIPS_REG_PC) == stop, 'unexpected stop at %#x' % m.reg_read(reg.UC_MIPS_REG_PC))
        return m.reg_read(reg.UC_MIPS_REG_V0)

    def param(self, offset, size=4):
        return int.from_bytes(self.m.mem_read(0x18070000 + offset, size), 'little')


def clocks(code):
    rows = []
    for strap in range(4):
        sim = Model(code, strap)
        values = [sim.run(pc) for pc in (0x9806b2cc, 0x9806b304, 0x9806b33c)]
        freq = values[2] * 1000000
        require(sim.run(0x9806b420, UART, freq, 115200) == 1, 'UART init')
        divisor = freq // 115200
        require(sim.events == [(UART, divisor << 8 | 0xe3), (UART+8, divisor//2)], 'UART format')
        require(sim.run(0x9806b420, UART, freq, 0) == 0 and len(sim.events) == 2,
                'invalid baud handling')
        rows.append(dict(strap_bits_2_1=strap, delay_scale=values[0], second_table=values[1],
                         uart_mhz=values[2], ucfg=hex(sim.regs[UART]), sample=sim.regs[UART+8]))
    return rows


def ddr(code, revision):
    sim = Model(code, strap=1, revision=revision)
    # End before PHY training. The controller timing calculation is then run
    # separately against the same parameters without asserting DDR readiness.
    sim.run(0x9806762c, stop=0x9806781c)
    require(sim.param(14876) == CHIP and sim.param(14860) == 0, 'Saturn profile')
    require(sim.param(448) == 800 and sim.param(15412) == 1250, 'DDR frequency/period')
    require(sim.param(15408, 1) == revision + 55, 'subrevision model')
    flag = sim.param(15405, 1)
    require(flag == int(revision >= 12), "revision flag")
    reset = [hex(v) for a, v in sim.events if a == GLB+0x28]
    require(reset == ['0x10', '0x0'], 'DDR reset pulse')
    sim.events.clear()
    sim.run(0x98063c28, 0)
    require(len(sim.events) == 10 and sim.events[-1][0] == GLB+0x861c and
            all(GLB+0x8600 <= a < GLB+0x8700 for a, _ in sim.events),
            'unexpected controller register')
    return dict(revision_flag=flag, simulated_revision=chr(revision+55), profile_mhz=sim.param(448),
                period_ps=sim.param(15412), reset_register_sequence=reset,
                controller_writes=[[hex(a), hex(v)] for a, v in sim.events])


def nand(code):
    sim = Model(code)
    ctx = GLOBALS + 15336
    sim.m.mem_write(ctx & 0x1fffffff, pack('<I', QSPI))
    require(sim.run(0x98062504, ctx) == 0, 'NAND reset')
    require(sim.events[:2] == [(QSPI+48, 255), (QSPI+16, 2)], 'RESET sequence')
    require((QSPI+56, 192) in sim.events and sim.regs[QSPI+52] & 255 == 15, 'GET FEATURE')
    stalled = Model(code)
    stalled.stuck = True
    stalled.m.mem_write(ctx & 0x1fffffff, pack('<I', QSPI))
    require(stalled.run(0x98062504, ctx) == 0xfffffff0 and len(stalled.delays) == 40,
            'controller timeout')
    errors = []
    for status, polls in [(1, 20), (4, 1), (8, 1)]:
        chip = Model(code)
        chip.m.mem_write(ctx & 0x1fffffff, pack('<I', QSPI))
        chip.regs[QSPI+0x3c] = status
        require(chip.run(0x98062450, ctx) == 0xfffffffb, 'device status error')
        require(chip.events.count((QSPI+56, 192)) == polls, 'status poll count')
        require(chip.run(0x98062504, ctx) == 0, 'stock reset wrapper return')
        errors.append(dict(status=status, polls=polls, status_rc=-5, reset_rc=0))
    return dict(status_cases=errors, controller_timeout_rc=-16,
                reset_and_status_writes=[[hex(a), hex(v)] for a, v in sim.events],
                delay_arguments=sim.delays)


def reviewed_bl2(backup):
    require(backup.is_file() and backup.stat().st_size == 4 << 20, 'backup file')
    data = backup.read_bytes()
    report = inspect(data)
    require(report['mtd0_sha256'] == '2de6433ad786cce81cc15efdb1ed6f10085dc773d9d95693f99353961ae8e9e9',
            'not the reviewed Nokia release')
    entry = report['entries']['bl2']
    start = report['fip_offsets'][0] + entry['offset']
    return report, start, data[start:start+entry['size']]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    args = parser.parse_args()
    report, start, code = reviewed_bl2(args.backup)
    address = Model(code).run(0x9806a778)
    require(address == 0x84000000, 'BL33 destination')
    result = dict(backup_sha256=report["mtd0_sha256"], bl2_offset=hex(start),
                  bl2_sha256=sha256(code).hexdigest(), chip_id_input=hex(CHIP),
                  clock_tables=clocks(code), ddr=[ddr(code, r) for r in (10, 12)],
                  spi_nand=nand(code), bl33_load_address=hex(address),
                  hardware_tested=False, phy_training_simulated=False)
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
