"""Controller byte order and standard library interoperability."""

import unittest

from machine import ELF, Machine

DATA = 0x18000


class ByteOrderTests(unittest.TestCase):
    def test_reverse(self):
        si = Machine(elf=ELF)
        for size in (0, 1, 2, 3, 6, 16, 24, 32, 255):
            data = bytes(range(size))
            si.store(DATA, b"[" + data + b"]")
            si.call("endian_change", DATA + 1, size)
            self.assertEqual(si.load(DATA, size + 2), b"[" + data[::-1] + b"]")
