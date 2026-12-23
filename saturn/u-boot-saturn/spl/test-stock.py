# SPDX-License-Identifier: GPL-2.0+
"""Run the real linked MIPS stock loader, including its failure paths."""
from stock_sim import Stock, backup


class Inject(Stock):
    def trace_pc(self, m, pc, size, name):
        super().trace_pc(m, pc, size, name)
        # SRAM references stay intact. Model transient DRAM faults after
        # reading the original, unmodified, pinned production snapshot.
        if name == 'sync_stock' and self.fault == 'readback':
            m.mem_write(0x4000000, b'\0')
        if name.startswith('mbedtls') and self.fault == 'signature' and self.rsa == 6:
            addr = 0x1000000 + 0x80a82 + 665
            m.mem_write(addr, bytes([m.mem_read(addr, 1)[0] ^ 1]))


def test(data):
    def case(name, expected, image=data):
        sim = Inject(image, name)
        rc = sim.run()
        assert rc == expected, (name, hex(rc), hex(expected))
        if rc:
            assert 'enter_stock' not in sim.events and 'BL33' not in sim.events
        if name in ('signature', 'readback'):
            assert sim.rsa == 6
        if name == 'signature':
            assert 'load_verified' not in sim.events

    for fault, rc in [('pll', 3), ('controller_stuck', 0x200), ('busy', 0x201),
                      ('id', 0x202), ('config', 0x203), ('ecc', 0x204), ('bad', 0x205),
                      ('reset_error', 0x20d), ('timing', 0x20e)]:
        case(fault, rc)
    for name, offset, rc in [('mirror', 0x100000, 0x206), ('reference', 0x210, 0x20a)]:
        copy = bytearray(data)
        copy[offset] ^= 1
        case(name, rc, bytes(copy))
    case('signature', 0x207)
    case('readback', 0x20b)
    case('reset_wait', 0)
    case('normal', 0)
    print('15 native SPL scenarios passed')


if __name__ == '__main__':
    test(backup())
