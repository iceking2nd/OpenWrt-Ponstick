# SPDX-License-Identifier: GPL-2.0+
"""Compare only the modeled clock and UART subset of the reviewed Nokia BL2."""
import argparse
from pathlib import Path
import runpy
import sys
from unicorn.mips_const import UC_MIPS_REG_A0

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
stock = runpy.run_path(str(ROOT / 'analyze-bl2-hardware.py'))
Boot = runpy.run_path(str(ROOT / 'spl/test-boot.py'))['Boot']


def compare(backup):
    _, _, code = stock['reviewed_bl2'](backup)
    timer = stock['Model'](code, strap=1)
    timer.run(0x98055238, 0, stop=0x9806b0a0)
    scale = timer.m.reg_read(UC_MIPS_REG_A0)
    if scale != 500:
        raise ValueError(f'Count scale {scale}')
    ref = stock['Model'](code, strap=1)
    ref.run(0x9806b420, stock['UART'], 125000000, 115200)
    # BL2 accesses additional device blocks, modeled exclusively as RAM.
    for page in (0x1403a000, 0x1401c000, 0x1401d000):
        ref.m.mem_map(page, 4096)
    ref.run(0x980550a0)
    boot = Boot('normal')
    boot.run()
    offsets = (0x9010, 0x9014, 0x9028, 0x902c)
    expected = [(a - stock['GLB'], v) for a, v in ref.events if a - stock['GLB'] in offsets]
    if boot.clocks != expected or [(0xb2224000 + a, v) for a, v in boot.config] != ref.events[:2]:
        raise ValueError(ref.events)
    print('BL2 matches Count argument, two UART and four CPU clock writes')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('backup', type=Path)
    compare(parser.parse_args().backup)
