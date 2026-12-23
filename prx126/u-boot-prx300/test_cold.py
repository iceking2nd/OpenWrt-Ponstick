# SPDX-License-Identifier: GPL-2.0+
"""Offline SFP BootROM / stock U-Boot / OpenWrt integration tests."""
import lzma
from pathlib import Path
import struct
import subprocess
import sys
import tarfile
from unicorn import UC_HOOK_CODE

from cold import prefix, out, here
from inspect_prx import check, uimage
from test_ram import machine, regs, UC_HOOK_MEM_WRITE, bootcore, core


def primary(linux):
    # Resolve the actual MIPS J in the uImage, not a fixed kernel build address.
    jump, = struct.unpack_from('>I', linux)
    check(jump >> 26 == 2, 'expected Linux entry jump')
    target = 0xa0000000 | ((jump & 0x3ffffff) << 2)
    offset = target - 0xa0020000
    check(linux[offset:offset+8] == bytes.fromhex('0000000f 000000c0'), 'sync/ehb')
    m = machine()
    m.mem_map(0x20000, (len(linux)+4095) & ~4095)
    m.mem_write(0x20000, linux)
    # Stop before writing SegCtl0. Unicorn does not implement PRX EVA.
    stop = target + 36
    check(linux[offset+36:offset+40] == bytes.fromhex('40882802'), 'expected SegCtl0')
    m.hook_add(UC_HOOK_CODE, lambda cpu, *_: cpu.emu_stop(), begin=stop, end=stop)
    m.emu_start(0xa0020000, 0, count=64)
    check(m.reg_read(regs.UC_MIPS_REG_PC) == stop, 'CPU0 entry')
    print(f'CPU0: 0xa0020000 -> {target:#x} -> EVA setup')
    return linux[offset+8:offset+100]


def secondary(spl, linux, eva):
    # Locate the actual CPS entry by its prologue through the coherent branch.
    prologue = bytes.fromhex('00808025 00a08825 8e372008 16e00006 00000000')
    check(linux.count(prologue) == 1 and b'PRX300 VMB: waking core' in linux,
          'expected PRX300 CPS kernel')
    entry = 0xa0020000 + linux.index(prologue)
    m = machine()
    m.mem_map(0, 0x20000)
    m.mem_write(0x1000, spl)
    m.mem_map(0x20000, (len(linux)+4095) & ~4095)
    m.mem_write(0x20000, linux)
    m.mem_map(0x16380000, 4096)
    m.mem_map(0x12320000, 4096)
    wedges = []
    m.hook_add(UC_HOOK_MEM_WRITE, lambda u,a,p,n,v,d: wedges.append(v),
               begin=0x12320280, end=0x12320283)
    # Core 1 VPE 0. Supply the same arguments as the SPL caller.
    m.reg_write(regs.UC_MIPS_REG_T9, 0xa00025f0)
    m.reg_write(regs.UC_MIPS_REG_A0, 2)
    m.reg_write(regs.UC_MIPS_REG_SP, 0xa001f000)

    def run(start, stop, hooked=False):
        m.emu_start(start, 0 if hooked else stop, count=100000)
        pc = m.reg_read(regs.UC_MIPS_REG_PC)
        check(pc == stop, f'unexpected PC {pc:#x}, expected {stop:#x}')

    wait = 0xa0002304
    run(0xa00025f0, wait)
    check(bytes(m.mem_read(0x160, 8)) == struct.pack('>II', 8, 0), 'IBL not ready')
    check(wedges == [0x800000cc], 'wrong ready interrupt')
    # Linux allocates the vector dynamically. Model the final argument setup
    # and jr from mips_cps_build_core_entry at a non-overlapping test address.
    vec = 0xa1000000
    check(0xa0020000 + len(linux) <= vec, 'kernel overlaps test vector')
    m.mem_map(0x1000000, 4096)
    m.mem_map(0x1fbf2000, 4096)
    m.mem_write(0x1fbf2008, struct.pack('>I', 0x33))
    m.mem_write(0x1000000, struct.pack('>6I', 0x34040005, 0x3c05bfbf,
                0x3c190000 | (entry >> 16), 0x37390000 | (entry & 65535),
                0x03200008, 0))
    # Model the sender and interrupt delivery. Execute the real IBL receiver.
    for op in (0, 1):
        m.mem_write(0x168, struct.pack('>II160x', op, vec))
        m.mem_write(0x12320280, struct.pack('>I', 0x800000c9))
        run(wait + 4, wait if not op else vec)
        check(wedges[-1] == 201, 'wrong GIC acknowledge')
    m.ctl_remove_cache(vec, vec + 4096)
    pos = entry - 0xa0020000 + 64
    check(linux[pos:pos+len(eva)] == eva, 'different secondary EVA setup')
    stop = entry + 64 + 28
    m.hook_add(UC_HOOK_CODE, lambda cpu, *_: cpu.emu_stop(), begin=stop, end=stop)
    run(vec, stop, hooked=True)
    check(m.reg_read(regs.UC_MIPS_REG_S7) == 0x33, 'not coherent')
    print(f'CPU2: SPL WAIT -> VMB 0xa0000168 -> IRQ 201 -> CPS {entry:#x}, coherent')


def handoff():
    script = uimage((out/'handoff.scr').read_bytes(), 0x05050600, 0)
    source = (here/'handoff.cmd').read_bytes()
    check(script == struct.pack('>II', len(source), 0) + source, 'stale script')
    for bank in ('A', 'B'):
        trace = [f'run switchbank{bank}', 'ubi part system_sw',
                 f'ubi read 0xA0400000 bootcore{bank}',
                 'secboot load_os 0x88000000 0xA0400000 0x800000',
                 f'ubi read 0x82000000 kernel{bank}', 'run flashargs addip addmisc',
                 'bootm 0x82000000']
        for fault, count in [('none', 7), ('bank', 1), ('mixed', 1), ('attach', 2),
                             ('bootcore', 3), ('loader', 4), ('kernel', 5),
                             ('args', 6), ('bootm', 7), ('eva', 0), ('invalid', 0)]:
            machine_name = 'PRX126_SFP_EVA_PON' if fault == 'eva' else 'PRX126_SFP_PON'
            result = subprocess.run(['/bin/sh', 'mock_uboot.sh', machine_name,
                                     'X' if fault == 'invalid' else bank, fault],
                                    cwd=here, capture_output=True, text=True, timeout=3)
            expected = trace[:count]
            if fault != 'none':
                expected.append('PRX126 SFP handoff stopped')
            check(result.returncode == int(fault != 'none') and
                  result.stdout.splitlines() == expected, f'{bank} {fault}: {result}')
    print('A/B handoff: 22 shell cases passed')


def damaged(fn, data, offset, *args):
    bad = bytearray(data)
    bad[offset] ^= 1
    try:
        fn(bytes(bad), *args)
    except ValueError:
        return
    raise AssertionError(f'corruption accepted at {offset:#x}')


def main():
    if not __debug__:
        raise RuntimeError('assertions required for Bootcore test')
    dump = Path(sys.argv[1]).read_bytes()
    buf, spl = prefix(dump)
    check((out/'sfp466.ddr').read_bytes() == buf[0x800:0xea8], 'stale DDR')
    for offset in (0x81c, 0xe84, 0xeb4, 0xf840):
        damaged(prefix, dump, offset)
    for offset in (4, 64):
        damaged(uimage, core, offset, 0x05050200, 0x88000000)
    handoff()
    with tarfile.open(sys.argv[2]) as tar:
        def get(name):
            return tar.extractfile('sysupgrade-maxlinear_prx126-sfp-pon/'+name).read()
        payload = uimage(get('bootcore'), 0x05050200, 0x88000000)
        check(payload == uimage(core, 0x05050200, 0x88000000), 'wrong bootcore')
        kernel = uimage(get('kernel'), 0x05050203, 0xa0020000)
    linux = lzma.LZMADecompressor(format=lzma.FORMAT_ALONE).decompress(kernel, 0x1000000)
    check(len(linux) == int.from_bytes(kernel[5:13], 'little'), 'kernel length')
    bootcore()
    secondary(spl, linux, primary(linux))


if __name__ == '__main__':
    main()
