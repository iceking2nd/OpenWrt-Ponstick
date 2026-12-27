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


def env(slot, flag, fs, installer=False, chain=False, extra_vars=()):
    digit = 7 if slot else 4
    cmd = f'bootcmd={"run uboot2 || " if chain else ""}run setparts process{slot} setbootargs setdtbargs b'
    args = f'more_args=root=/dev/mtdblock{digit} rootfstype={fs}'
    if installer:
        cmd = ('bootcmd=run setparts && setenv bootargs console=ttyS0,115200 '
               + args.split('=', 1)[1] + ' ${mtdparts} && bootm 0x85100000 - 0x85000000')
    parts = [cmd, args, 'web_wait=0', 'web_failsafe=0']
    if chain:
        parts.append(
            'uboot2=spi_nand read 0x85100000 0x7a00000 0x60000 && bootm 0x85100000'
            ' || spi_nand read 0x85100000 0x7b00000 0x60000 && bootm 0x85100000'
        )
    parts.extend(extra_vars)
    data = '\0'.join(parts).encode().ljust(131072-5, b'\0')
    return struct.pack('<IB', zlib.crc32(data), flag) + data


class Model:
    def __init__(self, m, case, bl33=False):
        self.case = case
        self.bl33 = bl33
        self.cfg = 0
        self.lock = 0
        self.wren = False
        self.row = self.col = 0
        self.reads = []
        self.ops = set()
        self.flash = {}
        self.progbuf = bytearray(b'\xff' * 2048)
        self.fs = 'squashfs' if 'sq' in case else 'erofs'
        self.slot = int('B' in case)
        self.ram = case == 'ram'
        self.network = self.ram or case.startswith('net')
        self.payload = b''
        self.command = 'nandinfo' if case == 'infoB' else 'slotboot auto'
        self.extra_commands = []
        if case == 'saveenv':
            self.command = 'printenv'
            self.extra_commands = ['setenv testvar hello123', 'saveenv']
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
                extra_vars = ()
                if case == 'bootcount':
                    extra_vars = ('upgrade_available=1', 'bootcount=0', 'bootlimit=3')
                elif case == 'rollback':
                    extra_vars = ('upgrade_available=1', 'bootcount=3', 'bootlimit=3')
                self.flash[(121 if i else 4)<<20] = env(
                    '' if case == 'dynamic' else self.slot ^ (i if case == 'disagree' else 0),
                    12+i, self.fs, case == 'installerB',
                    case.startswith('chain') or case in ('saveenv', 'bootcount', 'rollback'),
                    extra_vars)
        if case == 'badenv':
            for key in (4<<20, 121<<20):
                self.flash[key] = b'FAIL' + self.flash[key][4:]
        if case in ('fallback', 'fallbackecc', 'rollback'):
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
        if op == 0x06:
            assert ctrl == 0x0006
            self.wren = True
            return
        if op == 0xd8:
            assert ctrl == 0x5d8 and self.wren and reg % 64 == 0
            self.wren = False
            off = reg * 2048
            assert off in (0x400000, 0x7900000), hex(off)
            self.flash[off] = bytearray(b'\xff' * 131072)
            return
        if op == 0x10:
            assert ctrl == 0x510 and self.wren
            self.wren = False
            pos = reg * 2048
            base_off = pos & ~0x1ffff
            assert base_off in (0x400000, 0x7900000), hex(base_off)
            blk = bytearray(self.flash[base_off])
            off = pos - base_off
            blk[off:off+2048] = self.progbuf
            self.flash[base_off] = blk
            self.progbuf = bytearray(b'\xff' * 2048)
            return
        if op == 0x13:
            assert ctrl == 0x513 and reg < 65536
            self.row = reg
            self.reads.append(reg)
            pos = reg * 2048
            start = max(k for k in self.flash if k <= pos)
            off = pos - start
            self.page = bytes(self.flash[start][off:off+2048]).ljust(2048, b'\xff')
            return
        ext = rd(0x34)
        assert (ext & 255) == op and ext >> 31
        assert bool(v & 512) == (op in (0x1f, 0x02))
        if op == 0x9f:
            assert ext == 0x87e0019f
            result = 0x12c2 if self.case != 'badid' else 0xffff
        elif op == 0x1f:
            if reg == 0xb0:
                assert rd(0x3c) in (0, 16)
                self.cfg = rd(0x3c)
            elif reg == 0xa0:
                self.lock = rd(0x3c) & 0xff
            else:
                raise AssertionError(hex(reg))
            return
        elif op == 0x0f:
            if reg == 0xb0:
                result = self.cfg
            elif reg == 0xa0:
                result = self.lock
            elif reg == 0xc0:
                result = 0
                if self.row in corrected_pages:
                    result = 16
                if self.row == 3073 and self.case in ('ecc', 'fallbackecc'):
                    result = 32
            else:
                raise AssertionError(hex(reg))
        elif op == 0x02:
            assert self.wren and reg == 0 and ext == 0xbf200302 and ctrl == 0x2f02
            self.progbuf[self.col:self.col+4] = rd(0x3c).to_bytes(4, 'little')
            self.col += 4
            return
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
        if self.case == 'saveenv':
            assert b'Loading Environment from SPI-NAND... OK' in output
            assert b'Saving Environment to SPI-NAND... OK' in output
            assert output.endswith(prompt)
            a = bytes(self.flash[0x400000])
            b = bytes(self.flash[0x7900000])
            assert len(a) == 131072 and a == b
            crc, flag = struct.unpack('<IB', a[:5])
            assert crc == (zlib.crc32(a[5:]) & 0xffffffff)
            assert flag == 14
            entries = set(a[5:a.find(b'\x00\x00', 5)].split(b'\x00'))
            assert b'testvar=hello123' in entries
            assert b'bootcmd=run uboot2 || run setparts process0 setbootargs setdtbargs b' in entries
            return
        if self.case == 'bootcount':
            assert b'Boot attempt 1/3 on slot A' in output
            a, b = bytes(self.flash[0x400000]), bytes(self.flash[0x7900000])
            assert a == b
            entries = set(a[5:a.find(b'\x00\x00', 5)].split(b'\x00'))
            assert b'bootcount=1' in entries and b'upgrade_available=1' in entries
        if self.case == 'rollback':
            assert b'rolling back slot A -> B' in output
            a, b = bytes(self.flash[0x400000]), bytes(self.flash[0x7900000])
            assert a == b
            entries = set(a[5:a.find(b'\x00\x00', 5)].split(b'\x00'))
            assert b'bootcount=0' in entries and b'upgrade_available=0' in entries
            assert b'bootcmd=run uboot2 || run setparts process1 setbootargs setdtbargs b' in entries
            assert b'more_args=root=/dev/mtdblock7 rootfstype=erofs' in entries
        if self.case == 'infoB':
            assert b'Mirrored next slot B' in output and output.endswith(prompt)
            assert len(self.reads) == (256 if self.bl33 else 128)
            return
        if self.failure:
            assert b'Linux UHI' not in output and output.endswith(prompt)
            if self.case == 'badmarker':
                assert b'selector mismatch' in output
            if self.case == 'netbad':
                assert (self.bl33 or not self.ops) and b'CRC mismatch' in output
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
                assert (self.bl33 or not self.ops) and b'rdinit=/init' in args and b'root=' not in args
                start, end = [int(prop(k, 'x'), 16) for k in ('linux,initrd-start', 'linux,initrd-end')]
                assert not start % 4096 and end == 0x1000000 + len(self.payload)
                assert m.mem_read(start, 6) == b'070701'
            else:
                assert f'root=/dev/mtdblock{7 if self.slot else 4} rootfstype={self.fs} ro'.encode() in args
                if self.slot and not self.network:
                    n = len(corrected_pages.intersection(self.reads))
                    assert n and f'NAND corrected pages: {n}'.encode() in output
