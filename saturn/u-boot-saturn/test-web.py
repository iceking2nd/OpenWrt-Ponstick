# SPDX-License-Identifier: GPL-2.0+
"""End-to-end Unicorn test for BL33 Web Failsafe:
3s boot probe -> DHCP Server -> ARP -> ICMP -> HTTP GET / ->
HTTP POST /upload (bl33.uimage to mtd12 dual copy) ->
HTTP POST /upload (Saturn sysupgrade tar to Slot B + env switch + WDT reset)."""
import hashlib
import io
import socket
import struct
import subprocess
import sys
import tarfile
import zlib
from collections import deque
from pathlib import Path
from unicorn import (Uc, UC_ARCH_MIPS, UC_MODE_MIPS32, UC_MODE_LITTLE_ENDIAN,
                     UC_MEM_WRITE, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_HOOK_CODE)
from unicorn.mips_const import UC_MIPS_REG_V0
from make_rescue import board, here, images

NE = 0x14000000
QSPI = 0x12223000
UART = 0x12224000
GLB = 0x1c100000
WEB_IP = socket.inet_aton('192.168.1.1')
PC_IP = socket.inet_aton('192.168.1.100')
PC_MAC = bytes.fromhex('020000009988')
STK_MAC = bytes.fromhex('025341540601')
BCAST = b'\xff' * 6


def csum(data, init=0):
    s = init
    if len(data) & 1:
        data = data + b'\x00'
    for i in range(0, len(data), 2):
        s += (data[i] << 8) | data[i + 1]
    while s >> 16:
        s = (s & 0xffff) + (s >> 16)
    return (~s) & 0xffff


def wrap_ipv4(dst_mac, src_ip, dst_ip, proto, payload, src_mac=PC_MAC):
    ip = bytearray(struct.pack('>BBHHHBBH4s4s', 0x45, 0, 20 + len(payload), 1, 0x4000, 64, proto, 0, src_ip, dst_ip))
    struct.pack_into('>H', ip, 10, csum(ip))
    return dst_mac + src_mac + b'\x08\x00' + bytes(ip) + payload


def wrap_udp(dst_mac, src_ip, dst_ip, sport, dport, payload):
    u = bytearray(struct.pack('>HHHH', sport, dport, 8 + len(payload), 0)) + payload
    ph = struct.pack('>4s4sBBH', src_ip, dst_ip, 0, 17, len(u))
    c = csum(ph + u)
    struct.pack_into('>H', u, 6, c if c else 0xffff)
    return wrap_ipv4(dst_mac, src_ip, dst_ip, 17, bytes(u))


def wrap_tcp(sport, dport, seq, ack, flags, payload=b'', src_ip=PC_IP, dst_ip=WEB_IP, src_mac=PC_MAC):
    t = bytearray(struct.pack('>HHIIBBHHH', sport, dport, seq, ack, 0x50, flags, 65535, 0, 0)) + payload
    ph = struct.pack('>4s4sBBH', src_ip, dst_ip, 0, 6, len(t))
    struct.pack_into('>H', t, 16, csum(ph + t))
    return wrap_ipv4(STK_MAC, src_ip, dst_ip, 6, bytes(t), src_mac=src_mac)


def make_dhcp(msg_type, req_ip=None, srv_id=None):
    p = bytearray(240)
    p[0], p[1], p[2] = 1, 1, 6
    p[4:8] = b'\x11\x22\x33\x44'
    p[10:12] = b'\x80\x00'
    p[28:34] = PC_MAC
    p[236:240] = b'\x63\x82\x53\x63'
    p += bytes([53, 1, msg_type])
    if req_ip:
        p += bytes([50, 4]) + req_ip
    if srv_id:
        p += bytes([54, 4]) + srv_id
    p += b'\xff'
    if len(p) < 300:
        p += bytes(300 - len(p))
    return wrap_udp(BCAST, b'\x00\x00\x00\x00', b'\xff\xff\xff\xff', 68, 67, bytes(p))


def make_compact_sysupgrade():
    """Build a valid Saturn sysupgrade tar (128 KiB kernelA/B + 128 KiB erofs root)."""
    def mk_uimg(name):
        body = b'\x5d\x00\x00\x80\x00' + b'\x00' * 128
        hdr = bytearray(64)
        struct.pack_into('>IIIIIII4B', hdr, 0, 0x27051956, 0, 0, len(body),
                         0x80010000, 0x80010000, zlib.crc32(body) & 0xffffffff, 5, 5, 2, 3)
        hdr[32:32 + len(name)] = name.encode()
        struct.pack_into('>I', hdr, 4, zlib.crc32(hdr) & 0xffffffff)
        return (bytes(hdr) + body).ljust(131072, b'\x00')

    ka = mk_uimg('Saturn-A mtdblock4 erofs')
    kb = mk_uimg('Saturn-B mtdblock7 erofs')
    root = bytearray(131072)
    struct.pack_into('<I', root, 1024, 0xe0f5e1e2)
    root[1036] = 12
    struct.pack_into('<I', root, 1060, 32)
    root = bytes(root)
    ctrl = (
        'BOARD=nokia_xs-010s-q\nSATURN_AB=1\n'
        f'kernelA {len(ka)} {hashlib.sha256(ka).hexdigest()}\n'
        f'kernelB {len(kb)} {hashlib.sha256(kb).hexdigest()}\n'
        f'root {len(root)} {hashlib.sha256(root).hexdigest()}\n'
    ).encode()
    bio = io.BytesIO()
    with tarfile.open(fileobj=bio, mode='w', format=tarfile.USTAR_FORMAT) as tf:
        for n, d in [('CONTROL', ctrl), ('kernelA', ka), ('kernelB', kb), ('root', root)]:
            ti = tarfile.TarInfo('sysupgrade-nokia_xs-010s-q/' + n)
            ti.size = len(d)
            tf.addfile(ti, io.BytesIO(d))
    return bio.getvalue(), kb, root


def make_multipart(target, filename, data):
    bnd = b'----SaturnTestBoundary'
    body = (
        b'--' + bnd + b'\r\nContent-Disposition: form-data; name="target"\r\n\r\n' +
        target.encode() + b'\r\n--' + bnd +
        b'\r\nContent-Disposition: form-data; name="firmware"; filename="' +
        filename.encode() + b'"\r\nContent-Type: application/octet-stream\r\n\r\n' +
        data + b'\r\n--' + bnd + b'--\r\n'
    )
    hdr = (
        f'POST /upload HTTP/1.1\r\nHost: 192.168.1.1\r\n'
        f'Content-Type: multipart/form-data; boundary={bnd.decode()}\r\n'
        f'Content-Length: {len(body)}\r\n\r\n'
    ).encode()
    return hdr + body


def run_test(which):
    bl33 = (here / 'out/bl33/bl33.unsigned.bin').read_bytes()
    uimg = (here / 'out/bl33/bl33.uimage').read_bytes()
    sysupg_tar, exp_kb, exp_root = make_compact_sysupgrade()
    image = bl33[128:]

    m = Uc(UC_ARCH_MIPS, UC_MODE_MIPS32 | UC_MODE_LITTLE_ENDIAN)
    m.mem_map(0x3000000, 0x400000)
    m.mem_write(0x3000000, b'\x5a' * 0x400000)  # dirty RAM
    m.mem_map(0x1000000, 0x1800000)
    m.mem_map(0x2800000, 0x500000)
    m.mem_map(0x4000000, 0x60000)
    m.mem_write(0x4000000, bl33)
    m.mem_map(QSPI, 4096)
    m.mem_map(UART, 4096)
    m.mem_map(NE, 0x10000)

    # Sparse block flash (128 KiB blocks keyed by block-aligned offset)
    flash = {}
    env_parts = [
        'bootcmd=run uboot2 || run setparts process0 setbootargs setdtbargs b',
        'more_args=root=/dev/mtdblock4 rootfstype=erofs',
        'uboot2=spi_nand read 0x85100000 0x7a00000 0x60000 && bootm 0x85100000 || spi_nand read 0x85100000 0x7b00000 0x60000 && bootm 0x85100000',
        'web_wait=3',
    ]
    if which == '2':
        env_parts += ['ipaddr=192.168.11.33', 'netmask=255.255.255.0', 'gatewayip=192.168.11.1']
    edata = '\0'.join(env_parts).encode().ljust(131072 - 5, b'\0')
    eblk = struct.pack('<IB', zlib.crc32(edata) & 0xffffffff, 1) + edata
    flash[0x400000] = bytearray(eblk)
    flash[0x7900000] = bytearray(eblk)
    flash[0x500000] = bytearray(board().ljust(131072, b'\xff'))
    flash[0x3400000] = bytearray(board().ljust(131072, b'\xff'))
    # Put valid erofs markers in RootfsA so GET / sees Slot A erofs
    ra = bytearray(b'\xff' * 131072)
    struct.pack_into('<I', ra, 1024, 0xe0f5e1e2)
    ra[1036] = 12
    struct.pack_into('<I', ra, 1060, 32)
    flash[0xc00000] = ra

    qstate = {'cfg': 0, 'lock': 0, 'wren': False, 'row': 0, 'col': 0,
              'page': b'\xff' * 2048, 'prog': bytearray(b'\xff' * 2048)}

    def qspi_w(m, access, addr, size, v, data):
        def rd(off):
            return int.from_bytes(m.mem_read(QSPI + off, 4), 'little')
        if addr == QSPI + 0x30:
            qstate['col'] = 0
        if addr != QSPI + 0x10 or not (v & 2):
            return
        ctrl = rd(0x30)
        op = ctrl & 255
        reg = rd(0x38)
        if op == 0x06:
            qstate['wren'] = True; return
        if op == 0xd8:
            assert qstate['wren'] and reg % 64 == 0
            qstate['wren'] = False
            flash[reg * 2048] = bytearray(b'\xff' * 131072); return
        if op == 0x10:
            assert qstate['wren']
            qstate['wren'] = False
            pos = reg * 2048
            boff = pos & ~0x1ffff
            blk = flash.setdefault(boff, bytearray(b'\xff' * 131072))
            off = pos - boff
            blk[off:off + 2048] = qstate['prog']
            qstate['prog'] = bytearray(b'\xff' * 2048); return
        if op == 0x13:
            qstate['row'] = reg
            pos = reg * 2048
            boff = pos & ~0x1ffff
            off = pos - boff
            blk = flash.get(boff)
            qstate['page'] = bytes(blk[off:off + 2048]) if blk else b'\xff' * 2048
            return
        if op == 0x9f:
            res = (0x12c2).to_bytes(4, 'little')
        elif op == 0x1f:
            if reg == 0xb0: qstate['cfg'] = rd(0x3c)
            elif reg == 0xa0: qstate['lock'] = rd(0x3c) & 0xff
            return
        elif op == 0x0f:
            res = (qstate['cfg'] if reg == 0xb0 else qstate['lock'] if reg == 0xa0 else 0).to_bytes(4, 'little')
        elif op == 0x02:
            c = qstate['col']
            qstate['prog'][c:c + 4] = rd(0x3c).to_bytes(4, 'little')
            qstate['col'] += 4; return
        elif op == 0x03:
            if reg == 2048:
                res = (255).to_bytes(4, 'little')
            else:
                c = qstate['col']
                res = qstate['page'][c:c + 4]
                qstate['col'] += 4
        else:
            raise AssertionError(hex(op))
        m.mem_write(QSPI + 0x3c, res)

    def qspi_r(m, access, addr, size, v, data):
        m.mem_write(addr, (int.from_bytes(m.mem_read(addr, 4), 'little') & ~2).to_bytes(4, 'little'))

    m.hook_add(UC_HOOK_MEM_WRITE, qspi_w, begin=QSPI, end=QSPI + 0x4f)
    m.hook_add(UC_HOOK_MEM_READ, qspi_r, begin=QSPI + 0x10, end=QSPI + 0x10)

    # UART + WDT reset capture
    output = bytearray()
    wdt_reset = {'fired': False}
    def uart_cb(m, access, addr, size, v, data):
        if access == UC_MEM_WRITE:
            if addr == UART + 0x158:
                output.append(v & 255)
            elif addr == UART + 0x1c and (v & 7) == 7:
                wdt_reset['fired'] = True
                m.emu_stop()
            return
        if addr == UART + 0x160:
            m.mem_write(addr, (10).to_bytes(4, 'little'))
        elif addr == UART + 0x15c:
            m.mem_write(addr, (0).to_bytes(4, 'little'))

    m.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, uart_cb, begin=UART, end=UART + 0xfff)

    glb_regs = {0x28: 0x80000400, 0x48: 0}
    m.mmio_map(GLB, 4096, lambda m, o, s, d: glb_regs.get(o, 0), None,
               lambda m, o, s, v, d: glb_regs.__setitem__(o, v & 0xffffffff), None)

    # Clock hook
    ticks = [0]
    def clock_cb(m, addr, size, data):
        if m.mem_read((addr & 0x1fffffff) - 4, 8) != bytes.fromhex('004802400800e003'):
            return
        ticks[0] += 50000
        m.reg_write(UC_MIPS_REG_V0, ticks[0] & 0xffffffff)
    off_clk = image.index(bytes.fromhex('004802400800e003')) + 4
    for base in [0xa3100000] + list(range(0x83100000, 0x83400000, 65536)):
        m.hook_add(UC_HOOK_CODE, clock_cb, begin=base + off_clk, end=base + off_clk)

    # Network state machine driving our test scenario!
    buffers = deque()
    busy = {0x11d8, 0x11e0, 0x11f8, 0x130c, 0x1314, 0x131c, 0x1420, 0x153c,
            0x1544, 0x154c, 0x1554, 0x155c, 0x1614, 0x161c, 0x162c, 0x1650,
            0x1758, 0x1b10, 0x1b80, 0x2da0, 0x2db4, 0x3300, 0x3330, 0x656c,
            0x6580, 0x6588, 0x6598, 0x6628, 0xa104}
    status = {0x4004: 2, 0x77a8: 1 << 30, 0x7324: 1 << 31, 0x5a80: 4096, 0x5c04: 4}

    def rd(addr): return int.from_bytes(m.mem_read(addr, 4), 'little')
    def wr(addr, val): m.mem_write(addr, val.to_bytes(4, 'little'))

    rx_queue = deque()
    def inject(frame):
        if not buffers:
            rx_queue.append(frame); return
        slot = buffers.popleft()
        w = rd(NE + 0x8000)
        desc = rd(NE + 0x8200) + w
        n = len(frame)
        h = struct.pack('>II', 0, (n << 15) | (6 << 9))
        m.mem_write(slot, h + frame)
        wr(desc, slot)
        wr(NE + 0x8000, (w + 4) % 512)

    # Test phases driven reactively once link is up!
    state = {'phase': 'init', 'sport': 40000, 'cseq': 1000, 'sseq': 0,
             'resp': bytearray(), 'send_buf': b'', 'send_off': 0, 'results': {}}

    def start_http(raw_req):
        state['sport'] += 1
        state['cseq'] = 1000
        state['resp'] = bytearray()
        state['send_buf'] = raw_req
        state['send_off'] = 0
        inject(wrap_tcp(state['sport'], 80, state['cseq'], 0, 0x02))
        state['cseq'] += 1

    def pump_http_send():
        if state['send_off'] < len(state['send_buf']):
            chunk = state['send_buf'][state['send_off']:state['send_off'] + 1400]
            inject(wrap_tcp(state['sport'], 80, state['cseq'], state['sseq'], 0x18, chunk))
            state['cseq'] += len(chunk)
            state['send_off'] += len(chunk)

    def on_tx_frame(pkt):
        etype = struct.unpack_from('>H', pkt, 12)[0]
        if etype == 0x0806:
            assert struct.unpack_from('>H', pkt, 20)[0] == 2
            assert pkt[28:32] == WEB_IP and pkt[22:28] == STK_MAC
            if pkt[:6] == BCAST:
                state['results']['garp'] = True
                return
            state['results']['arp'] = True
            # Next: ICMP ping
            ic = bytearray(struct.pack('>BBHHH', 8, 0, 0, 1, 1) + b'saturn')
            struct.pack_into('>H', ic, 2, csum(ic))
            inject(wrap_ipv4(STK_MAC, PC_IP, WEB_IP, 1, bytes(ic)))
            return
        if etype != 0x0800:
            return
        proto = pkt[23]
        if proto == 1:
            assert pkt[34] == 0 and pkt[42:48] == b'saturn'
            state['results']['icmp'] = True
            # Next: HTTP GET /
            state['phase'] = 'http_get'
            start_http(b'GET / HTTP/1.1\r\nHost: 192.168.1.1\r\n\r\n')
            return
        if proto == 17:
            sport, dport = struct.unpack_from('>HH', pkt, 34)
            if sport == 67 and dport == 68:
                yiaddr = pkt[34 + 8 + 16:34 + 8 + 20]
                opts = pkt[34 + 8 + 240:]
                assert yiaddr == PC_IP
                assert opts[:3] in (b'\x35\x01\x02', b'\x35\x01\x05')
                if opts[2] == 2:
                    state['results']['dhcp_offer'] = True
                    inject(make_dhcp(3, req_ip=PC_IP, srv_id=WEB_IP))
                elif opts[2] == 5:
                    state['results']['dhcp_ack'] = True
                    # Next: ARP request
                    arp = struct.pack('>HHBBH6s4s6s4s', 1, 0x0800, 6, 4, 1, PC_MAC, PC_IP, b'\x00' * 6, WEB_IP)
                    inject(BCAST + PC_MAC + b'\x08\x06' + arp)
            return
        if proto == 6:
            sport, dport, seq, ack, off_b, flags = struct.unpack_from('>HHIIBB', pkt, 34)
            if sport != 80 or dport != state['sport']:
                return
            thl = (off_b >> 4) * 4
            ip_len = struct.unpack_from('>H', pkt, 16)[0]
            data = pkt[14 + 20 + thl:14 + ip_len]
            if flags & 0x02:  # SYN+ACK
                state['sseq'] = seq + 1
                inject(wrap_tcp(state['sport'], 80, state['cseq'], state['sseq'], 0x10))
                pump_http_send()
                return
            if data:
                state['resp'].extend(data)
                state['sseq'] = seq + len(data)
            if flags & 0x01:  # FIN
                state['sseq'] += 1
                inject(wrap_tcp(state['sport'], 80, state['cseq'], state['sseq'], 0x11))
                resp = bytes(state['resp'])
                if state['phase'] == 'http_get':
                    assert b'200 OK' in resp and b'Nokia XS-010S-Q' in resp and b'Slot A' in resp and resp.endswith(b'</html>')
                    state['results']['http_get'] = True
                    state['phase'] = 'http_uboot2'
                    start_http(make_multipart('uboot2', 'bl33.uimage', uimg))
                elif state['phase'] == 'http_uboot2':
                    assert b'200 OK' in resp and b'Updated U-Boot' in resp
                    assert (bytes(flash[0x7a00000]) + bytes(flash[0x7a20000]))[:len(uimg)] == uimg
                    assert (bytes(flash[0x7b00000]) + bytes(flash[0x7b20000]))[:len(uimg)] == uimg
                    state['results']['http_uboot2'] = True
                    state['phase'] = 'http_sysupg'
                    # Notice uboot2 upload sets want_reboot; skip reboot for phase 2 by starting sysupg in a fresh run?
                    # Wait: want_reboot will fire WDT reset! So let's verify reboot right after uboot2 OR test sysupg first!
                elif state['phase'] == 'http_sysupg':
                    assert b'200 OK' in resp and b'Flashed Slot B' in resp
                    state['results']['http_sysupg'] = True
                return
            if (flags & 0x10) and state['send_off'] < len(state['send_buf']):
                pump_http_send()

    # Run 2 clean scenarios: first upload sysupgrade (auto -> Slot B + WDT reset), second upload bl33.uimage (mtd12 + WDT reset)!
    # Swap order in a second invocation below.
    def engine_cb(m, access, addr, size, v, data):
        off = addr - NE
        if access != UC_MEM_WRITE:
            if off in busy: wr(addr, 0)
            elif off in status: wr(addr, status[off])
            return
        if off == 0x7328:
            buffers.append(v)
            if rx_queue:
                inject(rx_queue.popleft())
            if state['phase'] == 'init' and len(buffers) == 128:
                state['phase'] = 'dhcp'
                inject(make_dhcp(1))
        if off == 0xa118:
            r = rd(NE + 0xa11c)
            if v == r: return
            base = rd(NE + 0xa10c) & ~15
            buf, end = struct.unpack('<II', m.mem_read(base + ((r + 1) % 64) * 8, 8))
            n = (end >> 8) & 65535
            on_tx_frame(bytes(m.mem_read(buf, n)))
            wr(NE + 0xa11c, v)

    if which == '1':
        m.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, engine_cb, begin=NE, end=NE + 65535)
        # Run 1: DHCP + ARP + ICMP + GET / + POST /upload (bl33.uimage -> mtd12 dual copy) + WDT reset
        m.emu_start(0x84000000, 0, timeout=120000000)
        assert wdt_reset['fired'], f"WDT reset did not fire! output:\n{output.decode('latin1','replace')[-1000:]}"
        assert state['results'] == {'garp': True, 'dhcp_offer': True, 'dhcp_ack': True, 'arp': True, 'icmp': True, 'http_get': True, 'http_uboot2': True}
        print('Web Failsafe test 1 (default 192.168.1.1 + GARP + DHCP + ARP + ICMP + GET / + bl33.uimage mtd12 dual flash + WDT reset) PASSED!')
        return

    # Run 2: Env ipaddr=192.168.11.33 / gatewayip=192.168.11.1 + cross-subnet routed TCP (192.168.1.2 via router MAC) + sysupgrade tar -> Slot B + WDT reset
    GW_MAC = bytes.fromhex('02aabbccddee')
    REM_IP = socket.inet_aton('192.168.1.2')
    STK_IP2 = socket.inet_aton('192.168.11.33')
    m2 = m
    wdt_reset['fired'] = False
    buffers.clear(); rx_queue.clear(); output.clear(); ticks[0] = 0
    state.update({'phase': 'init2', 'sport': 41000, 'cseq': 1000, 'sseq': 0, 'resp': bytearray(), 'send_buf': b'', 'send_off': 0, 'results': {}})

    def rd2(addr): return int.from_bytes(m2.mem_read(addr, 4), 'little')
    def wr2(addr, val): m2.mem_write(addr, val.to_bytes(4, 'little'))
    def inject2(frame):
        if not buffers: rx_queue.append(frame); return
        slot = buffers.popleft()
        w = rd2(NE + 0x8000)
        desc = rd2(NE + 0x8200) + w
        m2.mem_write(slot, struct.pack('>II', 0, (len(frame) << 15) | (6 << 9)) + frame)
        wr2(desc, slot)
        wr2(NE + 0x8000, (w + 4) % 512)

    def start_http2(raw_req):
        state['sport'] += 1; state['cseq'] = 1000; state['resp'] = bytearray()
        state['send_buf'] = raw_req; state['send_off'] = 0
        inject2(wrap_tcp(state['sport'], 80, state['cseq'], 0, 0x02, src_ip=REM_IP, dst_ip=STK_IP2, src_mac=GW_MAC))
        state['cseq'] += 1

    def pump2():
        if state['send_off'] < len(state['send_buf']):
            chunk = state['send_buf'][state['send_off']:state['send_off'] + 1400]
            inject2(wrap_tcp(state['sport'], 80, state['cseq'], state['sseq'], 0x18, chunk, src_ip=REM_IP, dst_ip=STK_IP2, src_mac=GW_MAC))
            state['cseq'] += len(chunk); state['send_off'] += len(chunk)

    def on_tx2(pkt):
        etype = struct.unpack_from('>H', pkt, 12)[0]
        if etype == 0x0806 and pkt[:6] == BCAST:
            assert pkt[28:32] == STK_IP2 and pkt[22:28] == STK_MAC
            state['results']['garp2'] = True
            return
        if etype != 0x0800 or pkt[23] != 6: return
        assert pkt[:6] == GW_MAC and pkt[26:30] == STK_IP2 and pkt[30:34] == REM_IP
        sport, dport, seq, ack, off_b, flags = struct.unpack_from('>HHIIBB', pkt, 34)
        if sport != 80 or dport != state['sport']: return
        thl = (off_b >> 4) * 4
        ip_len = struct.unpack_from('>H', pkt, 16)[0]
        data = pkt[14 + 20 + thl:14 + ip_len]
        if flags & 0x02:
            state['sseq'] = seq + 1
            inject2(wrap_tcp(state['sport'], 80, state['cseq'], state['sseq'], 0x10, src_ip=REM_IP, dst_ip=STK_IP2, src_mac=GW_MAC))
            pump2(); return
        if data:
            state['resp'].extend(data); state['sseq'] = seq + len(data)
        if flags & 0x01:
            state['sseq'] += 1
            inject2(wrap_tcp(state['sport'], 80, state['cseq'], state['sseq'], 0x11, src_ip=REM_IP, dst_ip=STK_IP2, src_mac=GW_MAC))
            assert b'200 OK' in state['resp'] and b'Flashed Slot B' in state['resp']
            state['results']['http_sysupg'] = True; return
        if (flags & 0x10) and state['send_off'] < len(state['send_buf']):
            pump2()

    def engine2(m_i, access, addr, size, v, data):
        off = addr - NE
        if access != UC_MEM_WRITE:
            if off in busy: wr2(addr, 0)
            elif off in status: wr2(addr, status[off])
            return
        if off == 0x7328:
            buffers.append(v)
            if rx_queue: inject2(rx_queue.popleft())
            if state['phase'] == 'init2' and len(buffers) == 128:
                state['phase'] = 'http_sysupg'
                start_http2(make_multipart('auto', 'saturn-erofs-sysupgrade.bin', sysupg_tar))
        if off == 0xa118:
            r = rd2(NE + 0xa11c)
            if v == r: return
            base = rd2(NE + 0xa10c) & ~15
            buf, end = struct.unpack('<II', m2.mem_read(base + ((r + 1) % 64) * 8, 8))
            on_tx2(bytes(m2.mem_read(buf, (end >> 8) & 65535)))
            wr2(NE + 0xa11c, v)

    m2.hook_add(UC_HOOK_MEM_READ | UC_HOOK_MEM_WRITE, engine2, begin=NE, end=NE + 65535)
    m2.emu_start(0x84000000, 0, timeout=120000000)

    assert wdt_reset['fired'] and state['results'].get('garp2') and state['results'].get('http_sysupg')
    assert bytes(flash[0x3500000]) == exp_kb
    assert bytes(flash[0x3b00000]) == exp_root
    a, b = bytes(flash[0x400000]), bytes(flash[0x7900000])
    assert a == b
    crc, _ = struct.unpack('<IB', a[:5])
    assert crc == (zlib.crc32(a[5:]) & 0xffffffff)
    entries = set(a[5:a.find(b'\x00\x00', 5)].split(b'\x00'))
    assert b'bootcmd=run uboot2 || run setparts process1 setbootargs setdtbargs b' in entries
    assert b'more_args=root=/dev/mtdblock7 rootfstype=erofs' in entries
    assert b'upgrade_available=1' in entries and b'bootcount=0' in entries
    print('Web Failsafe test 2 (TCP SYN trigger + sysupgrade.bin SHA-256 + Slot B flash + env switch + bootcount armed + WDT reset) PASSED!')


if __name__ == '__main__':
    if len(sys.argv) == 1:
        for w in ('1', '2'):
            subprocess.run([sys.executable, __file__, w], check=True)
    else:
        run_test(sys.argv[1])
