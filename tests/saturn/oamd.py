#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Run the MIPS event loop and libuci against an isolated fake PON channel."""
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time

root = Path(__file__).resolve().parents[2]
src = root / 'package/saturn/saturn-pond/src'
stage = root / 'staging_dir/target-mipsel_mips1_glibc'
compiler, = root.glob('staging_dir/toolchain-mipsel_mips1_*/bin/mipsel-openwrt-linux-gcc')
os.environ['STAGING_DIR'] = str(stage)

with tempfile.TemporaryDirectory() as name:
    tmp = Path(name)
    exe = tmp / 'oamd'
    host, stub = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    subprocess.run([compiler, '-Wall', '-Wextra', '-Werror', '-O2',
                    f'-DOAM_TEST={stub.fileno()}', f'-DPON="{name}/"', f'-DRUN="{name}/"',
                    '-I', src, '-I', stage/'usr/include', '-L', stage/'usr/lib',
                    src/'oamd.c', src/'oam.c', src/'ctc.c', src/'dpoe.c',
                    '-luci', '-lubox', '-o', exe], check=True)
    (tmp/'epon_mac').write_text('02:00:00:00:00:01\n')
    (tmp/'epon_key').write_text('')
    (tmp/'epon_enc').write_text('')
    (tmp/'gpon').write_text("config gpon 'onu'\n option epon_loid 'TEST'\n"
                            " option epon_password 'demo'\n option ploam_password 'unused'\n")

    def link(mask):
        (tmp/'new').write_text(f'reg_mask=0x{mask:08x}\n')
        (tmp/'new').replace(tmp/'llid')

    def status(state, auth):
        for _ in range(40):
            assert proc.poll() is None
            if (tmp/'daemon.json').exists():
                s = (tmp/'daemon.json').read_text()
                assert all(x not in s for x in ('TEST', 'demo', 'unused'))
                data = json.loads(s)
                if data['oam_state'] == state and data['loid_auth'] == auth:
                    return data
            time.sleep(.05)
        raise AssertionError((state, auth))

    link(0)
    host.settimeout(2)
    proc = subprocess.Popen(['qemu-mipsel', '-L', stage/'root-cortina', exe],
                            pass_fds=(stub.fileno(),))
    stub.close()
    try:
        assert status('WAIT_LLID', 'Idle')['tx_frames'] == 0
        link(1)
        hello = host.recv(128)
        assert len(hello) == 60 and hello[11] == 1 and hello[16] == 8
        peer = bytearray(hello)
        peer[11] = 2
        peer[24] = 0
        host.send(peer)
        echo = host.recv(128)
        assert len(echo) == 62 and echo[51] == 11 and echo[34] == 2 and echo[35:50] == peer[19:34]
        peer[16] = 0x50
        peer[34:60] = b'\x02' + hello[19:34] + bytes.fromhex('fe 07 111111 01 30 000000')
        host.send(peer)
        assert host.recv(128)[16] == 0x50
        req = peer[:17] + bytes.fromhex('fe 111111 05 01 0001 01') + bytes(34)
        host.send(req)
        resp = host.recv(128)
        assert len(resp) == 62 and resp[26:] == bytes(20)+b'TEST'+bytes(8)+b'demo'
        req[22:25] = bytes.fromhex('03 0000')
        host.send(req)
        assert status('SEND_ANY', 'Success')['ctc30']
        link(3)
        status('WAIT_LLID', 'Idle')
        link(1)
        status('ACTIVE_SEND_LOCAL', 'Idle')
    finally:
        proc.terminate()
        proc.wait(timeout=3)
        host.close()
    assert proc.returncode == 0 and not (tmp/'daemon.json').exists()
    print('MIPS oamd fake LLID, discovery, authentication, reconnect and shutdown passed')
