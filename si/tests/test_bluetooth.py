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

    def test_classic_uses_receive_pool(self):
        from kernel import seed_scheduler
        si = Machine(elf=ELF)
        if "classic_authenticate" not in si.symbols:
            self.skipTest("Build with SDK=1 to include the controller archive")
        seed_scheduler(si)
        si.call("bulk_start")
        contents = bytes(range(128))
        si.store(DATA, contents)
        si.call("classic_authenticate", DATA, DATA + 16, DATA + 32, DATA + 64, budget=150000)
        output = si.load(DATA + 64, 16)
        self.assertNotEqual(output, contents[64:80])
        self.assertEqual(si.load(DATA, 64), contents[:64])
        self.assertEqual(si.load(DATA + 80, 48), contents[80:])
        self.assertNotEqual(si.read(0xB55C + 32, "I"), (0,))
        self.assertEqual(si.call("buffer_largest", 0xB55C), 12216)
