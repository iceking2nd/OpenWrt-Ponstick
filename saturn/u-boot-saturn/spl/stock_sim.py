# SPDX-License-Identifier: GPL-2.0+
"""Hardware model for the linked SPL. No host crypto, copying or PC handoff."""
import argparse
from pathlib import Path
import runpy
from struct import unpack, unpack_from
from unicorn import UC_HOOK_CODE, UC_PROT_READ, UC_PROT_WRITE, UC_PROT_EXEC, UcError
import unicorn.mips_const as reg

from nand_model import ID, PAGE, SIZE

base = runpy.run_path(str(Path(__file__).with_name('test-boot.py')))
OUT = base['OUT']
SYMS = {name: int(addr, 16) for addr, _, name in
        (line.split() for line in (OUT / 'stock.symbols').read_text().splitlines())}
IMAGE = (OUT / 'stock-test.bin').read_bytes()
TARGET = 0x84006360
MASK = 0x1fffffff


class Stock(base['Boot']):
    def __init__(self, data, fault='normal'):
        super().__init__(fault, IMAGE, SYMS)
        assert isinstance(data, bytes) and len(data) == SIZE
        self.data = data
        self.q = {0x0c: 0x600, 0x10: 0, 0x30: 0, 0x34: 0, 0x38: 0, 0x40: 0x1010101}
        self.saved = self.q.copy()
        self.cold_trace = []
        self.reset = self.ident = False
        self.pages = self.column = self.busy = self.rsa = 0
        self.events = []
        m = self.m
        m.mem_unmap(0, 0x8000000)
        m.mem_map(0, 0x8000000, UC_PROT_READ | UC_PROT_WRITE)
        m.mem_protect(0x4000000, 0x45000, UC_PROT_READ | UC_PROT_WRITE | UC_PROT_EXEC)
        m.mmio_map(0x12223000, 4096, self.qread, None, self.qwrite, None)
        for name in ('sync_stock', 'nand_snapshot', 'verify_stock', 'load_verified', 'enter_stock',
                     'mbedtls_rsa_rsassa_pkcs1_v15_verify', 'spl_halt', 'spl_exception'):
            pc = SYMS[name]
            m.hook_add(UC_HOOK_CODE, self.trace_pc, name, pc, pc)
        m.hook_add(UC_HOOK_CODE, self.trace_pc, 'BL33', 0x84000000, 0x84000000)

    def trace_pc(self, m, pc, size, name):
        self.events.append(name)
        if name.startswith('mbedtls'):
            self.rsa += 1
        if name == 'spl_halt':
            m.emu_stop()

    def qwrite(self, m, off, size, v, _):
        assert size == 4 and off in self.q
        if not self.ident:
            self.cold_trace.append((off, v))
        self.q[off] = v
        if off != 0x10 or not (v & 2):
            return
        assert not (v & 0x200)
        if self.fault == 'controller_stuck':
            return
        self.q[off] &= ~2
        access, ext, addr = self.q[0x30], self.q[0x34], self.q[0x38]
        if access == 0xff:
            assert not self.reset and not self.pages
            self.reset = True
            self.busy = int(self.fault == 'reset_wait')
        elif access == 0xf00:
            assert self.reset and not self.ident
            if ext == 0xbf00000f:
                assert addr == 0xc0
                self.q[0x3c] = 1 if self.busy or self.fault == 'busy' else 0
                self.busy = 0
                if self.fault == 'reset_error':
                    self.q[0x3c] = 4
            else:
                assert ext == 0xbfe0029f and self.q[0x40] == 0x07010101
                self.ident = True
                self.q[0x3c] = 0 if self.fault == 'id' else int.from_bytes(ID, 'little') << 8
        elif access == 0x513:
            assert self.ident and self.q[0x40] == 0x07010101
            assert self.q[0x0c] & 0x600 == 0 and addr == self.pages < SIZE // PAGE
            self.pages += 1
            self.busy = 1
            self.column = 0
        elif access == 0xf0f:
            assert ext == 0xbf00000f and addr in (0xc0, 0xb0)
            if addr == 0xb0:
                val = 0 if self.fault == 'config' else 0x10
            elif self.busy or self.fault == 'busy':
                val = 1
                self.busy = 0
            elif self.pages == 1 and self.fault == 'ecc':
                val = 0x20
            else:
                val = 0x10 if self.pages == 65 else 0
            self.q[0x3c] = val
        elif access == 0xf03:
            assert ext == 0x87200003 and addr == PAGE and self.pages % 64 == 1
            self.q[0x3c] = 0 if self.fault == 'bad' else 255
        else:
            assert access == 0x2f03 and ext == 0x87200303 and addr == 0
            assert not self.busy and self.pages and self.column < PAGE
            self.q[0x3c] = unpack_from('<I', self.data, (self.pages-1)*PAGE+self.column)[0]
            self.column += 4

    def qread(self, m, off, size, _):
        assert size == 4
        if off == 0x40 and self.reset and self.fault == 'timing':
            return 0
        return self.q[off]

    def run(self):
        m = self.m
        source = SYMS['__args_base']
        m.mem_write(source & MASK, bytes(range(16)))
        m.reg_write(reg.UC_MIPS_REG_A0, source)
        m.reg_write(reg.UC_MIPS_REG_SP, 0xdeadbeef)
        m.reg_write(reg.UC_MIPS_REG_GP, 0x12345678)
        try:
            m.emu_start(SYMS['_start'], TARGET, timeout=90000000)
        except UcError:
            print('PC', hex(m.reg_read(reg.UC_MIPS_REG_PC)), self.events, self.serial)
            raise
        pc = m.reg_read(reg.UC_MIPS_REG_PC)
        log = unpack('<20I', m.mem_read(SYMS['spl_log'] & MASK, 80))
        print(self.fault, 'pc', hex(pc), 'stage', log[1], 'rc', hex(log[2]),
              'pages', self.pages, 'rsa', self.rsa, self.serial.decode().splitlines())
        assert pc in (TARGET, SYMS['spl_halt']), self.events
        frame = m.mem_read(SYMS['spl_incoming'] & MASK, 56)
        assert frame[40:] == bytes(range(16)) and unpack_from('<I', frame, 36)[0] == 16
        if self.fault != 'controller_stuck':
            assert all(self.q[k] == v for k, v in self.saved.items())

        if pc == TARGET:
            assert log[1:3] == (9, 0) and self.rsa == 6 and self.pages == 2048
            assert self.events[-2:] == ['enter_stock', 'BL33']
            assert m.reg_read(reg.UC_MIPS_REG_SP) == 0x801fff70
            assert m.reg_read(reg.UC_MIPS_REG_GP) == 0x84049550
            assert m.reg_read(reg.UC_MIPS_REG_RA) == 0
            assert m.mem_read(0x4000000, 278864) == self.data[0x3b378:0x7f4c8]
            assert unpack('<I', m.mem_read(SYMS['corrected_pages'] & MASK, 4))[0] == 1
        else:
            assert log[2] and 'BL33' not in self.events
        return log[2]


def backup():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    path = parser.parse_args().backup
    if not __debug__ or not path.is_file() or path.stat().st_size != SIZE:
        parser.error('requires assertions and a 4 MiB regular backup file')
    return path.read_bytes()


if __name__ == '__main__':
    raise SystemExit(int(Stock(backup()).run() != 0))
