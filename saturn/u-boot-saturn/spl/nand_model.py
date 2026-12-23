# SPDX-License-Identifier: GPL-2.0+
"""Logical MX35LF1GE4AB read commands on a frozen, OOB-free mtd0 snapshot."""
from dataclasses import dataclass, field

PAGE = 2048
BLOCK = 128 * 1024
SIZE = 4 * 1024 * 1024
ID = bytes.fromhex('c212')
RESET, READ_ID, GET_FEATURE, PAGE_READ, CACHE_READ = 0xff, 0x9f, 0x0f, 0x13, 0x03


class NandError(Exception):
    pass


@dataclass(frozen=True)
class Faults:
    ident: bytes = ID
    bad_blocks: frozenset = field(default_factory=frozenset)
    corrected: frozenset = field(default_factory=frozenset)
    uncorrectable: frozenset = field(default_factory=frozenset)
    stuck: int | None = None


class ReadOnlyNand:
    def __init__(self, data, faults=Faults()):
        if type(data) is not bytes or len(data) != SIZE:
            raise NandError('expected immutable 4 MiB mtd0')
        self._data = data
        self.faults = faults
        self.page = None
        self.busy = 0
        self.pages = self.corrections = 0

    def _ecc(self):
        if self.page in self.faults.uncorrectable:
            return 0x20
        return 0x10 if self.page in self.faults.corrected else 0

    def command(self, opcode, address=0, length=0):
        if opcode == RESET:
            self.page, self.busy = None, 1
            return
        if opcode == GET_FEATURE and address == 0xc0:
            if self.busy:
                if self.page is None or self.page != self.faults.stuck:
                    self.busy -= 1
                return 1
            return self._ecc()
        if self.busy:
            raise NandError('device busy')
        if opcode == READ_ID:
            return self.faults.ident
        if opcode == PAGE_READ:
            self.page = None
            if not 0 <= address < SIZE // PAGE:
                raise NandError('page bounds')
            if address * PAGE // BLOCK in self.faults.bad_blocks:
                raise NandError('bad block')
            self.page, self.busy = address, 1
            self.pages += 1
            return
        if opcode == CACHE_READ:
            if self.page is None or address < 0 or length <= 0 or address + length > PAGE:
                raise NandError('invalid cache read')
            if self._ecc() == 0x20:
                raise NandError('uncorrectable ECC')
            start = self.page * PAGE + address
            return self._data[start:start + length]
        raise NandError('unsupported read-only command')

    def wait(self):
        for _ in range(20):
            status = self.command(GET_FEATURE, 0xc0)
            if not status & 1:
                if status & 0x20:
                    raise NandError('uncorrectable ECC')
                if status & 0x10:
                    self.corrections += 1
                return
        raise NandError('busy timeout')

    def snapshot(self):
        self.command(RESET)
        self.wait()
        if self.command(READ_ID) != ID:
            raise NandError('unexpected NAND ID')
        pages = []
        for page in range(SIZE // PAGE):
            self.command(PAGE_READ, page)
            self.wait()
            pages.append(self.command(CACHE_READ, 0, PAGE))
        return b''.join(pages)
