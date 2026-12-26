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


class LibraryTests(unittest.TestCase):
    def test_sdk(self):
        import hashlib
        si = Machine(elf=ELF)
        if "ssp_confirm" not in si.symbols:
            self.skipTest("Build with SDK=1 to include the BR23 toolbox")
        output = DATA + 512
        for n in (0, 1, 3, 55, 56, 57, 63, 64, 65, 119, 120, 127, 128, 256):
            message = bytes(range(n))
            si.store(DATA, message)
            si.store(output - 1, b"[" + bytes(32) + b"]")
            si.call("sha256Compute", DATA, n, output, budget=50000)
            self.assertEqual(si.load(output - 1, 34), b"[" + hashlib.sha256(message).digest() + b"]")
