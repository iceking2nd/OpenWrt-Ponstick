# SPDX-License-Identifier: GPL-2.0+
"""Storage side of the offline tests. Use the actual sysupgrade tar members."""
from pathlib import Path
import struct
import tarfile
import zlib
import lzma
import tempfile
import subprocess
from unicorn import UC_HOOK_MEM_WRITE
from unicorn.mips_const import (UC_MIPS_REG_A0, UC_MIPS_REG_A1, UC_MIPS_REG_PC)
from make_rescue import board, images, here

base = 0x12223000
corrected_pages = {27527, 27917, 28277, 28919, 29131, 29510}


def env(slot, flag, fs, installer=False):
    digit = 7 if slot else 4
    cmd = f'bootcmd=run setparts process{slot} setbootargs setdtbargs b'
    args = f'more_args=root=/dev/mtdblock{digit} rootfstype={fs}'
    if installer:
        cmd = ('bootcmd=run setparts && setenv bootargs console=ttyS0,115200 '
               + args.split('=', 1)[1] + ' ${mtdparts} && bootm 0x85100000 - 0x85000000')
    data = (cmd + '\0' + args).encode().ljust(131072-5, b'\0')
    return struct.pack('<IB', zlib.crc32(data), flag) + data


class Model:
    def __init__(self, m, case):
        self.case = case
        self.cfg = 0
        self.row = self.col = 0
        self.reads = []
        self.ops = set()
        self.flash = {}
        self.fs = 'squashfs' if 'sq' in case else 'erofs'
        self.slot = int('B' in case)
        self.ram = case == 'ram'
        self.network = self.ram or case.startswith('net')
        self.payload = b''
        self.command = 'nandinfo' if case == 'infoB' else 'slotboot auto'
        dtb = board()
        self.failure = case in ('disagree', 'badid', 'badblock', 'badroot',
                                'badcrc', 'badslot', 'dtb', 'timeout', 'dynamic',
                                'badmarker', 'netbad', 'ecc', 'badenv')
        m.mem_map(0, 0x1000000)
        m.mem_map(0x2800000, 0x500000)
        m.mem_map(base, 4096)
        m.hook_add(UC_HOOK_MEM_WRITE, self.write, begin=base, end=base+0x4f)
        pack, = images.glob('*-' + self.fs + '-sysupgrade.bin')
        with tarfile.open(pack) as t:
            def read(name):
                return t.extractfile('sysupgrade-nokia_xs-010s-q/' + name).read()
            root = read('root')[:2048]
            for i, slot in enumerate('AB'):
                data = read('kernel' + slot)
                if case in ('badcrc', 'fallback'):
                    data = data[:128] + bytes([data[128] ^ 1]) + data[129:] if i == 0 else data
                if case == 'badslot':
                    data = read('kernelB')
                if case == 'badmarker':
                    data = bytearray(read('kernelB'))
                    data[39] = ord('A')
                    data[49] = ord('4')
                    data[4:8] = bytes(4)
                    struct.pack_into('>I', data, 4, zlib.crc32(data[:64]))
                if case == 'dtb':
                    dtb = dtb.replace(b'RootfsA', b'RootfsX')
                self.flash[(5+47*i)<<20] = dtb
                self.flash[(6+47*i)<<20] = bytes(data)
                self.flash[(12+47*i)<<20] = bytes(2048) if case == 'badroot' else root
                self.flash[(121 if i else 4)<<20] = env(
                    '' if case == 'dynamic' else self.slot ^ (i if case == 'disagree' else 0),
                    12+i, self.fs, case == 'installerB')
        if case == 'badenv':
            for key in (4<<20, 121<<20):
                self.flash[key] = b'FAIL' + self.flash[key][4:]
        if case in ('fallback', 'fallbackecc'):
            self.slot = 1
        if case in ('badblock', 'badroot', 'badcrc', 'dtb', 'badslot', 'badmarker', 'ecc'):
            self.command = 'slotboot A'
        if case == 'manualB':
            self.flash[4<<20] = bytes(131072)
            self.flash[121<<20] = bytes(131072)
            self.command = 'slotboot B'
        self.kernel = self.flash[(6+47*self.slot)<<20]
        if self.network:
            generic, = images.glob('*-erofs-kernel-uImage.bin')
            self.kernel = generic.read_bytes()
            self.payload = (here/'out/saturn-rescue.bin').read_bytes() if self.ram else self.kernel
            crc = zlib.crc32(self.payload) ^ int(case == 'netbad')
            target = 'ram' if self.ram else 'AB'[self.slot]
            self.command = f'netboot {target} test.bin {crc:08x}'
        self.entry = int.from_bytes(self.kernel[20:24], 'big')

    def write(self, m, access, addr, size, v, data):
        def rd(off):
            return int.from_bytes(m.mem_read(base+off, 4), 'little')
        if addr == base+0x30:
            self.col = 0
        if addr != base+0x10 or not v & 2:
            return
        # Unicorn writes START after this callback. The read hook below
        # implements request completion on the following poll.
        ctrl = rd(0x30)
        op = ctrl & 255
        reg = rd(0x38)
        self.ops.add(op)
        if op == 0x13:
            assert ctrl == 0x513 and reg < 65536
            self.row = reg
            self.reads.append(reg)
            pos = reg * 2048
            start = max(k for k in self.flash if k <= pos)
            off = pos - start
            self.page = self.flash[start][off:off+2048].ljust(2048, b'\xff')
            return
        ext = rd(0x34)
        assert (ext & 255) == op and ext >> 31
        assert bool(v & 512) == (op == 0x1f)
        if op == 0x9f:
            assert ext == 0x87e0019f
            result = 0x12c2 if self.case != 'badid' else 0xffff
        elif op == 0x1f:
            assert reg == 0xb0 and rd(0x3c) in (0, 16)
            self.cfg = rd(0x3c)
            return
        elif op == 0x0f:
            assert reg in (0xb0, 0xc0)
            result = self.cfg if reg == 0xb0 else 0
            if reg == 0xc0 and self.row in corrected_pages:
                result = 16
            if reg == 0xc0 and self.row == 3073 and self.case in ('ecc', 'fallbackecc'):
                result = 32
        elif op == 0x03:
            assert self.cfg == 16
            if reg == 2048:
                assert ext == 0x87200003
                result = 0 if self.case == 'badblock' and self.row == 3072 else 255
            else:
                assert reg == 0 and ext == 0x87200303 and ctrl == 0x2f03
                result = self.page[self.col:self.col+4]
                self.col += 4
        else:
            raise AssertionError(op)
        m.mem_write(base+0x3c, result if isinstance(result, bytes) else result.to_bytes(4, 'little'))

    def check(self, m, output, prompt=b'Saturn-RAM> '):
        assert self.cfg == 0
        if self.case in ('fallback', 'fallbackecc'):
            assert b'Rejected slot A' in output and b'Checking slot B' in output
        if self.case == 'infoB':
            assert b'Mirrored next slot B' in output and output.endswith(prompt)
            assert len(self.reads) == 128
            return
        if self.failure:
            assert b'Linux UHI' not in output and output.endswith(prompt)
            if self.case == 'badmarker':
                assert b'selector mismatch' in output
            if self.case == 'netbad':
                assert not self.ops and b'CRC mismatch' in output
            return
        assert m.reg_read(UC_MIPS_REG_PC) == self.entry
        assert m.reg_read(UC_MIPS_REG_A0) == 0xfffffffe
        assert m.reg_read(UC_MIPS_REG_A1) == 0x82c00000
        n = int.from_bytes(self.kernel[12:16], 'big')
        raw = lzma.decompress(self.kernel[64:64+n])
        assert m.mem_read(0x10000, len(raw)) == raw
        with tempfile.NamedTemporaryFile() as tmp:
            tmp.write(m.mem_read(0x2c00000, 131072))
            tmp.flush()

            def prop(key, typ='s'):
                return subprocess.check_output(['fdtget', '-t', typ, tmp.name, '/chosen', key]).strip()
            args = prop('bootargs')
            if self.ram:
                assert not self.ops and b'rdinit=/init' in args and b'root=' not in args
                start, end = [int(prop(k, 'x'), 16) for k in ('linux,initrd-start', 'linux,initrd-end')]
                assert not start % 4096 and end == 0x1000000 + len(self.payload)
                assert m.mem_read(start, 6) == b'070701'
            else:
                assert f'root=/dev/mtdblock{7 if self.slot else 4} rootfstype={self.fs} ro'.encode() in args
                if self.slot and not self.network:
                    n = len(corrected_pages.intersection(self.reads))
                    assert n and f'NAND corrected pages: {n}'.encode() in output
