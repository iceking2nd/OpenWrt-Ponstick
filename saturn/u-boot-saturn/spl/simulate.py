# SPDX-License-Identifier: GPL-2.0+
"""Host-only, pinned Nokia SPL-to-stock-BL33 functional simulation."""
import argparse
from hashlib import sha256
import json
from pathlib import Path
import runpy
from struct import unpack
import sys

from cryptography.exceptions import InvalidSignature, UnsupportedAlgorithm
from unicorn import UcError, UC_PROT_READ, UC_PROT_EXEC, UC_PROT_WRITE
import unicorn.mips_const as reg

from nand_model import ReadOnlyNand, NandError, SIZE
HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent))
from signed_fip import STOCK, read_file, verify
from ssb import inspect, require

sram = runpy.run_path(str(HERE / 'test-boot.py'))
SYMS, MASK = sram['SYMS'], sram['MASK']
ENTRY, TARGET = 0x84000000, 0x84006360
STACK, GP = 0x801fff70, 0x84049550


def verified_payload(data):
    # Validate the actual bytes returned by NAND; never reopen the source.
    report = inspect(data)
    start = report['fip_offsets'][0]
    blob = data[start:start + report['fip_size']]
    parts = {role: blob[e['offset']:e['offset'] + e['size']]
             for role, e in report['entries'].items()}
    verify(parts)
    # A self-consistent package alone does not establish manufacturer identity.
    require(report['mtd0_sha256'] == STOCK, 'not the pinned Nokia release')
    payload = parts['bl33']
    require(len(payload) == 278864, 'unexpected BL33 size')
    return payload, dict(mtd0_sha256=report['mtd0_sha256'], fip_copies=len(report['fip_offsets']),
                         verified_certificates=len(parts) - 2,
                         bl2_sha256=report['entries']['bl2']['sha256'],
                         bl33_sha256=sha256(payload).hexdigest(), bl33_bytes=len(payload))


class Simulation:
    def __init__(self, nand, fault='normal'):
        self.board = sram['Boot'](fault)
        self.nand = nand
        self.events = []
        self.entered = False
        self.verification = None

    def stage(self, name):
        self.events.append(name)

    def load(self, payload):
        m = self.board.m
        # Materialize only the two regions needed by the stock entry. Preserve
        # sparse DDR test writes when changing from MMIO to executable memory.
        capacity = (len(payload) + 4095) & ~4095
        for base, size in [(ENTRY & MASK, capacity), (0x1ff000, 4096)]:
            m.mem_unmap(base, size)
            m.mem_map(base, size, UC_PROT_READ | UC_PROT_WRITE)
            for off, word in self.board.dram.items():
                if base <= off < base + size:
                    m.mem_write(off, word.to_bytes(4, 'little'))
        m.mem_write(ENTRY & MASK, payload)
        m.mem_protect(ENTRY & MASK, capacity, UC_PROT_READ | UC_PROT_EXEC)
        # Make failure to clear the new stack observable.
        m.mem_write(STACK & MASK, b'\xa5' * (0x80200000 - STACK))

    def handoff(self):
        m = self.board.m
        self.entered = True
        m.emu_start(ENTRY, TARGET, count=512)
        require(m.reg_read(reg.UC_MIPS_REG_PC) == TARGET, 'BL33 entry timeout')
        require(m.reg_read(reg.UC_MIPS_REG_GP) == GP, 'BL33 GP')
        require(m.reg_read(reg.UC_MIPS_REG_SP) == STACK, 'BL33 SP')
        require(m.reg_read(reg.UC_MIPS_REG_RA) == 0, 'BL33 RA')
        require(not any(m.mem_read(STACK & MASK, 0x80200000 - STACK)), 'BL33 stack clear')

    def run(self):
        try:
            self.stage('SRAM')
            board = self.board
            require(board.execute() == SYMS['spl_halt'], 'SPL instruction budget')
            log = unpack('<20I', board.m.mem_read(SYMS['spl_log'] & MASK, 80))
            require(log[:4] == (0x53504c31, 5, 0, 1) and board.serial.endswith(b'SPL READY\r\n'),
                    f'SPL stage {log[1]} error {log[2]}')
            self.stage('NAND')
            data = self.nand.snapshot()
            self.stage('VERIFY')
            payload, self.verification = verified_payload(data)
            self.stage('LOAD')
            self.load(payload)
            require(board.m.mem_read(ENTRY & MASK, len(payload)) == payload, 'BL33 DDR readback')
            self.stage('HANDOFF')
            self.handoff()
            self.stage('BL33_STARTUP')
            return self.result(True, entry=hex(ENTRY),
                               target=hex(TARGET), sp=hex(STACK), gp=hex(GP))
        except (ValueError, InvalidSignature, UnsupportedAlgorithm, NandError, UcError, KeyError) as exc:
            return self.result(False, error=str(exc) or type(exc).__name__)

    def result(self, ok, **detail):
        return dict(ok=ok, stages=list(self.events), entered_bl33=self.entered,
                    verification=self.verification,
                    uart=self.board.serial.decode('ascii', errors='replace').splitlines(),
                    pages=self.nand.pages, corrected_pages=self.nand.corrections, **detail)


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Hardware model requires assertions')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    args = parser.parse_args()
    try:
        result = Simulation(ReadOnlyNand(read_file(args.backup, SIZE))).run()
    except (ValueError, NandError, OSError) as exc:
        result = dict(ok=False, stages=['INPUT'], error=str(exc))
    print(json.dumps(result, indent=2))
    sys.exit(0 if result['ok'] else 1)
