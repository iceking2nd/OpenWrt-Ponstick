# SPDX-License-Identifier: GPL-2.0+
"""Boot the release binary and drive its real Ethernet and TFTP stack offline."""
import sys
import subprocess
import unicorn.mips_const as regs
import struct
import zlib
from pathlib import Path
from collections import deque
from unicorn import (Uc, UC_ARCH_MIPS, UC_MODE_MIPS32, UC_MODE_LITTLE_ENDIAN,
                     UC_MEM_WRITE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_HOOK_CODE)
from unicorn.mips_const import UC_MIPS_REG_PC, UC_MIPS_REG_V0

cases = ('ok', 'badcrc', 'retry', 'oack', 'linkdown', 'busy', 'badfifo', 'badaddr', '1000', '2500', 'no-parent')
if len(sys.argv) == 2:
    for case in cases:
        subprocess.run([sys.executable, *sys.argv, case], check=True)
    sys.exit(0)
case = sys.argv[2]
m = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 | UC_MODE_LITTLE_ENDIAN)
image = Path(sys.argv[1]).read_bytes()
m.mem_map(0x3000000, 0x400000)
m.mem_write(0x3000000, b'\x5a' * 0x400000)
m.mem_map(0x1000000, 0x1800000)
bl33 = case.startswith('bl33:')
entry = 0x84000000 if bl33 else 0xa3100000
if bl33:
    m.mem_map(0x4000000, 0x45000)
    m.mem_write(0x4000000, image)
    image = image[128:]
    assert image == Path(sys.argv[1]).with_name('u-boot.bin').read_bytes()
else:
    m.mem_write(0x3100000, image)
m.mem_map(0x12224000, 4096)
m.mem_map(0x14000000, 0x10000)
ne = 0x14000000
# Preserve unrelated reset bits and only reset a network engine we used.
glb = 0x1c100000
rst = 0x28
unrelated = 0x80000400
mask = 0x0401002f
global_regs = {rst: unrelated}
resets = []


def global_read(m, offset, size, data):
    return global_regs.get(offset, 0)


def global_write(m, offset, size, value, data):
    global_regs[offset] = value
    if offset != rst:
        return
    value &= 0xffffffff
    assert size == 4 and (value & ~mask) == unrelated
    if value & mask == mask:
        assert rd(ne + 0xa100) == rd(ne + 0x7104) == 0
        assert not (rd(ne + 0xa900) & (1 << 31))
    resets.append(value)


output = bytearray()
keys = bytearray()
prompt = b'Saturn-BL33> ' if bl33 else b'Saturn-RAM> '
payload = bytes(range(256)) * 265 + b'complete'
if case == 'file':
    payload = Path(sys.argv[3]).read_bytes()
if case == 'overflow':
    payload = bytes(0x1800001)
block = 1468 if case in ('oack', 'file', 'overflow') else 512
crc = zlib.crc32(payload)
commands = deque(['setenv ipaddr 192.0.2.2', 'setenv serverip 192.0.2.1',
                  'setenv netmask 255.255.255.0', f'rescue test.bin {crc:08x}', 'nistat'])


if case == 'badcrc':
    commands[-2] = 'rescue test.bin 00000000'
if case == 'badaddr':
    commands[-2] = 'tftpboot a3100000 test.bin'
if case == 'retry':
    commands.insert(3, 'rescue test.bin 00000000')
if case in ('1000', '2500'):
    commands.insert(3, 'setenv xfi_speed ' + case)
if case == 'no-parent':
    commands = deque(['back'])
if case == 'ok':
    commands.insert(3, 'ping 192.0.2.1')
    commands.append('back')
    context = {getattr(regs, 'UC_MIPS_REG_' + name): 0x86000100 + 8*i
               for i, name in enumerate('S0 S1 S2 S3 S4 S5 S6 S7 K0 K1 GP SP FP RA'.split())}
    for reg, val in context.items():
        m.reg_write(reg, val)
    m.mem_map(0x6000000, 4096)


boot = None
if bl33 or case.startswith('boot:'):
    from boot_model import Model, base as qspi
    boot = Model(m, case.split(':')[1], bl33=bl33)
    commands = deque((list(commands)[:3] + [boot.command] if boot.network else [boot.command]) + boot.extra_commands)
    payload, block = boot.payload, 1468

    if bl33:
        if boot.command == 'slotboot auto':
            commands.clear()  # exercise the actual countdown, no simulated command
        else:
            keys.append(32)  # stop autoboot before manual recovery

    def complete(m, access, addr, size, value, data):
        if boot.case != 'timeout':
            m.mem_write(addr, (int.from_bytes(m.mem_read(addr, 4), "little") & ~2).to_bytes(4, "little"))

    m.hook_add(UC_HOOK_MEM_READ, complete, begin=qspi+16, end=qspi+16)


def uart(m, access, addr, size, value, data):
    if access == UC_MEM_WRITE:
        assert addr == 0x12224158, hex(addr)
        output.append(value & 255)
        if output.endswith(prompt):
            if not commands:
                m.emu_stop()
            else:
                keys.extend(commands.popleft().encode() + b'\r')
        return
    if addr == 0x12224160:
        v = 8 if keys else 10
    elif addr == 0x1222415c:
        v = keys.pop(0)
    else:
        raise AssertionError(hex(addr))
    m.mem_write(addr, v.to_bytes(4, 'little'))


# Simulate CP0 Count at the return from timer_read_counter, also after relocation.
ticks = 0


def clock(m, addr, size, data):
    global ticks
    if m.mem_read((addr & 0x1fffffff) - 4, 8) != bytes.fromhex("004802400800e003"):
        return
    ticks += 50000
    m.reg_write(UC_MIPS_REG_V0, ticks & 0xffffffff)


offset = image.index(bytes.fromhex('004802400800e003')) + 4
bases = {0xa3100000}
reloc_base = 0x83000000 if bl33 else 0xa3000000
bases.update(range(reloc_base + 0x100000, reloc_base + 0x400000, 65536))
for base in sorted(bases):
    m.hook_add(UC_HOOK_CODE, clock, begin=base + offset, end=base + offset)
m.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, uart, begin=0x12224000, end=0x12224fff)


def rd(addr):
    return int.from_bytes(m.mem_read(addr, 4), 'little')


def wr(addr, val):
    m.mem_write(addr, val.to_bytes(4, 'little'))


buffers = deque()
seen = set()
acks = []
writes = []
server = bytes.fromhex('020000001001')
sip = bytes([192, 0, 2, 1])
client = bytes.fromhex('025341540601')
cip = bytes([192, 0, 2, 2])


def inject(frame, extended=False, q=0, port=6):
    slot = buffers.popleft()
    w = rd(ne + 0x8000 + 4*q)
    desc = rd(ne + 0x8200 + 4*q) + w
    n = len(frame) + (8 if extended else 0)
    h = struct.pack('>II', 0, (int(extended) << 31) | (n << 15) | (port << 9))
    m.mem_write(slot, h + (bytes(8) if extended else b'') + frame)
    wr(desc, slot)
    wr(ne + 0x8000 + 4*q, (w + 4) % 512)


def checksum(buf):
    if len(buf) % 2:
        buf += b'\0'
    v = sum(x[0] for x in struct.iter_unpack('>H', buf))
    while v >> 16:
        v = (v >> 16) + (v & 65535)
    return v ^ 65535


def peer(frame):
    assert frame[6:12] == client
    if frame[12:14] == b'\x08\x06':
        assert frame[38:42] == sip and not any(frame[42:])
        reply = client + server + frame[12:20] + b'\0\2' + server + sip + client + cip
        inject(reply, port=7)
        inject(reply, True, 7)
        return
    assert frame[:6] == server and frame[26:34] == cip + sip
    if frame[23] == 1:
        echo = b'\x00\x00\x00\x00' + frame[38:14+int.from_bytes(frame[16:18], 'big')]
        echo = echo[:2] + struct.pack('>H', checksum(echo)) + echo[4:]
        inject(client + server + frame[12:26] + sip + cip + echo)
        return
    src, dest, length, _ = struct.unpack('>HHHH', frame[34:42])
    msg = frame[42:34 + length]
    if dest == 69:
        assert msg.startswith(b'\0\1test.bin\0octet\0'), msg
        num = 1 if block == 512 else 0
        if num == 0:
            assert b'blksize\x001468\x00' in msg
    else:
        assert dest == 1069 and msg[:2] == b'\0\4'
        ack = int.from_bytes(msg[2:4], 'big')
        acks.append(ack)
        num = ack + 1
        if ack * block > len(payload):
            return
    chunk = payload[(num - 1)*block:num*block]
    msg = struct.pack('>HH', 3, num) + chunk
    if num == 0:
        msg = b'\x00\x06blksize\x001468\x00'
    body = struct.pack('>HHHH', 1069, src, len(msg)+8, 0) + msg
    ip = struct.pack('>BBHHHBBH', 0x45, 0, 20+len(body), num, 0, 64, 17, 0) + sip + cip
    ip = ip[:10] + struct.pack('>H', checksum(ip)) + ip[12:]
    inject(client + server + b'\x08\0' + ip + body, num % 2)


busy = {0x11d8, 0x11e0, 0x11f8, 0x130c, 0x1314, 0x131c, 0x1420, 0x153c,
        0x1544, 0x154c, 0x1554, 0x155c, 0x1614, 0x161c, 0x162c, 0x1650,
        0x1758, 0x1b10, 0x1b80, 0x2da0, 0x2db4, 0x3300, 0x3330, 0x656c,
        0x6580, 0x6588, 0x6598, 0x6628, 0xa104}
status = {0x4004: 2, 0x77a8: 1 << 30, 0x7324: 1 << 31, 0x5a80: 4096, 0x5c04: 4}


if case == 'busy':
    busy.remove(0x2da0)
if case == "badfifo":
    status[0x8000] = 512
if case == 'linkdown':
    status[0x5a80] = 0


def engine(m, access, addr, size, v, data):
    off = addr - ne
    if access != UC_MEM_WRITE:
        if off in busy:
            wr(addr, 0)
        elif off in status:
            wr(addr, status[off])
        return
    writes.append((off, v))
    if off == 0x7328:
        assert not (v & 127) and v not in buffers
        buffers.append(v)
        seen.add(v)
    if off == 0xa118:
        r = rd(ne + 0xa11c)
        if v == r:
            return
        assert v == (r+2) % 64
        base = rd(ne + 0xa10c) & ~15
        hdr, ctrl = struct.unpack('<II', m.mem_read(base + r*8, 8))
        buf, end = struct.unpack('<II', m.mem_read(base + ((r+1)%64)*8, 8))
        n = (end >> 8) & 65535
        assert 60 <= n <= 1514 and end == 0x20000000 | (n << 8)
        assert ctrl == 0x41001000
        assert struct.unpack('<IIII', m.mem_read(hdr, 16)) == (
            0x002505ea, 65536+n, 0, 0x20002030 | (n << 15))
        peer(bytes(m.mem_read(buf, n)))
        wr(ne + 0xa11c, v)


m.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, engine, begin=ne, end=ne+65535)
m.mmio_map(glb, 4096, global_read, None, global_write, None)
try:
    if boot:
        m.emu_start(entry, boot.entry, timeout=180000000)
    else:
        m.emu_start(0xa3100000, context[regs.UC_MIPS_REG_RA] if case == 'ok' else 0, count=4000000000 if case in ("file", "overflow") else 80000000)
finally:
    print(output.decode(errors='replace')[-800:], hex(m.reg_read(UC_MIPS_REG_PC)),
          len(buffers), len(writes), len(acks))
if (case == 'ok' or (boot and boot.network and m.reg_read(UC_MIPS_REG_PC) == boot.entry)
        or (bl33 and boot.case in ('badid', 'badenv', 'timeout'))):
    assert resets[-2:] == [unrelated | mask, unrelated]
else:
    assert (unrelated | mask) not in resets
if boot:
    if bl33:
        if output.endswith(prompt):
            assert 0x83300000 <= m.reg_read(UC_MIPS_REG_PC) < 0x83400000
        assert b'Hit any key to stop autoboot' in output
        assert b'Saturn-RAM>' not in output
        if boot.command == 'slotboot auto':
            assert b'slotboot auto' not in output
        assert m.mem_read(0x3100000, len(image)) == image
    boot.check(m, output, prompt)
    print(case, 'passed')
    sys.exit(0)
if case == 'ok':
    assert b'is alive' in output and output.endswith(b'back\r\n')
    assert all(m.reg_read(reg) == val for reg, val in context.items())
    assert m.reg_read(UC_MIPS_REG_PC) == context[regs.UC_MIPS_REG_RA]
    assert not (rd(ne+0xa900) & (1 << 31))
else:
    assert output.endswith(prompt) and not commands
assert rd(ne+0xa100) == rd(ne+0x7104) == 0
if case == 'overflow':
    assert b'TFTP range error' in output and b'RAM verified' not in output
    assert m.mem_read(0x1000000, 64) == bytes(64)
    sys.exit(0)
if case in ('badcrc', 'linkdown', 'busy', 'badfifo', 'badaddr', 'no-parent'):
    assert b'RAM verified' not in output
    assert bytes(m.mem_read(0x1000000, 64)) == bytes(64)
    if case == 'badcrc':
        assert b'CRC mismatch' in output
    elif case == 'linkdown':
        assert b'XFI1 link down' in output and not acks
    elif case == "badfifo":
        assert b"NI fault at +8000" in output and not buffers
    elif case == 'busy':
        assert b'NI fault at +2da0' in output and not buffers
    elif case == 'no-parent':
        assert b'No safe parent' in output and not writes
    else:
        assert not acks and m.mem_read(0x3100000, 64) == image[:64]
    sys.exit(0)
assert output.count(b'RAM verified') == 1
assert len(seen) == len(buffers) == 128
assert acks == list(range(int(block == 512), len(payload)//block + 2)) * (2 if case == 'retry' else 1)
assert m.mem_read(0x1000000, len(payload)) == payload
if case not in ('1000', '2500'):
    assert writes.index((0xc000, 0x6190)) < writes.index((0xd000, 0x61f0))
assert rd(ne + 0x585c) == {'1000': 1, '2500': 17}.get(case, 0)
assert rd(ne + 0xc104) & 32768 and not rd(ne + 0xd104) & 32768
