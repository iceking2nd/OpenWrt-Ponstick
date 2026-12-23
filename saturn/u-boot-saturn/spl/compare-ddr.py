# SPDX-License-Identifier: GPL-2.0+
"""Compare independently executed MIPS traces, never load boot media."""
from pathlib import Path
import argparse
import runpy
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
stock = runpy.run_path(str(ROOT / 'analyze-bl2-hardware.py'))
Board = runpy.run_path(str(ROOT / 'spl/test-ddr.py'))['Board']
GLB = stock['GLB']


class Reference(stock['Model']):
    def read(self, m, off, size, base):
        if base != GLB:
            raise ValueError('unexpected peripheral')
        if off == 0x8228:
            pi = self.regs[GLB + 0x8010]
            return int((pi >> 16 & 31) >= 3) | (int(pi >> 24 >= 3) << 8)
        if off == 0x8714:
            return 0
        return super().read(m, off, size, base)


def compare(backup):
    _, _, code = stock['reviewed_bl2'](backup)
    ref = Reference(code, strap=1, revision=12)
    for off, value in [(0x9014, 0x345678), (0x870c, 1), (0x8388, 33), (0x8220, 0x80088800)]:
        ref.regs[GLB + off] = value
    ref.run(0x9806762c, stop=0x980654d4)
    expected = [(a - GLB, v) for a, v in ref.events]
    actual = Board("symmetric")
    actual.run()
    # Compare up to the first diagnostic start, before the new eye-search policy.
    observed = actual.trace[:actual.trace.index((0x8600, 4)) + 1]
    for i, (x, y) in enumerate(zip(expected, observed)):
        if x != y:
            raise ValueError(f'write {i}: BL2 {x[0]:#x}={x[1]:#x}, SPL {y[0]:#x}={y[1]:#x}')
    if len(expected) != len(observed):
        raise ValueError((len(expected), len(observed)))
    print(len(expected), 'ordered writes match through first diagnostic command')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    compare(parser.parse_args().backup)
