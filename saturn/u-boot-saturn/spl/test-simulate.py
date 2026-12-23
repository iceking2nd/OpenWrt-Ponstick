# SPDX-License-Identifier: GPL-2.0+
"""Fault injection is confined to private memory copies of the stock snapshot."""
from pathlib import Path
import argparse
from hashlib import sha256

from unicorn import UC_HOOK_CODE
import unicorn.mips_const as reg
from nand_model import (ReadOnlyNand, Faults, NandError, SIZE, PAGE, PAGE_READ,
                        CACHE_READ, GET_FEATURE, READ_ID, ID)
from simulate import Simulation, STOCK, ENTRY, MASK, TARGET, inspect, read_file


def rejected(fn, message):
    try:
        fn()
    except NandError as exc:
        assert message in str(exc), exc
    else:
        raise AssertionError(message)


def commands(data):
    chip = ReadOnlyNand(data)
    rejected(lambda: ReadOnlyNand(data[:-1]), '4 MiB')
    rejected(lambda: ReadOnlyNand(bytearray(data)), 'immutable')
    assert chip.command(READ_ID) == ID
    rejected(lambda: chip.command(CACHE_READ, 0, 1), 'invalid cache')
    for row in (-1, SIZE // PAGE):
        rejected(lambda: chip.command(PAGE_READ, row), 'bounds')
    chip.command(PAGE_READ, 1)
    rejected(lambda: chip.command(CACHE_READ, 0, 1), 'busy')
    chip.wait()
    assert chip.command(GET_FEATURE, 0xc0) == 0
    assert chip.command(CACHE_READ, PAGE-4, 4) == data[2*PAGE-4:2*PAGE]
    for col, length in ((-1, 1), (PAGE-1, 2), (0, 0)):
        rejected(lambda: chip.command(CACHE_READ, col, length), 'invalid cache')
    for opcode in (0x06, 0x1f, 0x02, 0x10, 0xd8):
        rejected(lambda: chip.command(opcode), 'unsupported')
    assert chip.snapshot() == data
    print('NAND command, bounds and immutability tests passed')


class ReadbackError(Simulation):
    def load(self, payload):
        super().load(payload)
        self.board.m.mem_write((ENTRY & MASK) + 32, bytes([payload[32] ^ 1]))


class LostStack(Simulation):
    def handoff(self):
        def corrupt(m, pc, size, _):
            m.reg_write(reg.UC_MIPS_REG_SP, 0)
        self.board.m.hook_add(UC_HOOK_CODE, corrupt, None, ENTRY+0x4f8, ENTRY+0x4f8)
        super().handoff()


def test(data):
    assert sha256(data).hexdigest() == STOCK
    commands(data)
    report = inspect(data)
    count = 0

    def scenario(name, stage, reason='', *, snapshot=data, faults=Faults(),
                 board='normal', sim=Simulation):
        nonlocal count
        result = sim(ReadOnlyNand(snapshot, faults), board).run()
        assert result['ok'] == (stage == 'BL33_STARTUP'), (name, result)
        assert result['stages'][-1] == stage, (name, result)
        assert result['entered_bl33'] == (stage in ('HANDOFF', 'BL33_STARTUP'))
        assert reason in result.get('error', ''), (name, result)
        assert (result['verification'] is not None) == (stage in ('LOAD', 'HANDOFF', 'BL33_STARTUP'))
        if stage == 'SRAM':
            assert result['pages'] == 0
        if result['ok']:
            assert result['pages'] == SIZE // PAGE and result['target'] == hex(TARGET)
            assert result['corrected_pages'] == len(faults.corrected)
            assert result['verification']['bl33_sha256'] == report['entries']['bl33']['sha256']
        print(name, stage, result.get('error', 'OK'))
        count += 1

    def damage(*offsets):
        tmp = bytearray(data)
        for offset in offsets:
            tmp[offset] ^= 1
        return bytes(tmp)

    def offsets(role):
        e = report['entries'][role]
        return [base + e['offset'] + e['size'] - 1 for base in report['fip_offsets']]

    scenario('stock', 'BL33_STARTUP')
    scenario('corrected', 'BL33_STARTUP', board='memory_first',
             faults=Faults(corrected=frozenset((0, 64, 2047))))
    scenario('DDR failed', 'SRAM', 'error 3', board='pll')
    scenario('SRAM exception', 'SRAM', 'error 261', board='exception')
    scenario('wrong ID', 'NAND', 'ID', faults=Faults(ident=b'XX'))
    scenario('timeout', 'NAND', 'busy timeout', faults=Faults(stuck=0))
    scenario('bad block', 'NAND', 'bad block', faults=Faults(bad_blocks=frozenset([1])))
    scenario('ECC failed', 'NAND', 'uncorrectable', faults=Faults(uncorrectable=frozenset([512])))
    scenario('header', 'VERIFY', 'GPT CRC', snapshot=damage(0x210))
    scenario('partition array', 'VERIFY', 'array CRC', snapshot=damage(0x438))
    scenario('FIP header', 'VERIFY', 'FIP header', snapshot=damage(report['fip_offsets'][0]))
    scenario('divergent copies', 'VERIFY', 'copies differ', snapshot=damage(offsets('trusted_key')[1]))
    for role in ('bl2', 'bl33'):
        scenario(role, 'VERIFY', role + ' content digest', snapshot=damage(*offsets(role)))
    for role in list(report['entries'])[2:]:
        scenario(role, 'VERIFY', 'InvalidSignature', snapshot=damage(*offsets(role)))
    scenario('changed padding', 'VERIFY', 'pinned', snapshot=damage(SIZE-1))
    scenario('DDR load corruption', 'LOAD', 'readback', sim=ReadbackError)
    scenario('BL33 stack fault', 'HANDOFF', 'BL33 SP', sim=LostStack)
    print(count, 'end-to-end scenarios passed')


if __name__ == '__main__':
    if not __debug__:
        raise RuntimeError('Tests require assertions')
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    test(read_file(parser.parse_args().backup, SIZE))
