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


class ExchangeTests(unittest.TestCase):
    def test_radio_offsets(self):
        si = Machine(elf=ELF)
        base = si.symbols["le_controller"]
        self.assertEqual(base, 0xF1E0)
        count = base + 0x2140
        si.write(count, "B", 2)
        for slot in (0, 1):
            radio = si.call("le_radio_alloc")
            self.assertEqual(radio, base + 72 + 596 * slot)
            si.call("le_attach", slot, radio)
            self.assertEqual(si.read(base + 2*slot, "H"), (0x8000 | (radio - base),))
        self.assertEqual(si.read(base + 4, "6H"), (0,) * 6)
        self.assertEqual(si.read(count, "B"), (2,))


class LibraryTests(unittest.TestCase):
    def test_sdk(self):
        import hashlib
        si = Machine(elf=ELF)
        if "ssp_confirm" not in si.symbols:
            self.skipTest("Build with SDK=1 to include the BR23 toolbox")
        self.assertFalse(si.imports, "Unexpected call into the factory flash layout")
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
        if si.symbols["classic_authenticate"] in si.imports:
            with self.assertRaisesRegex(AssertionError, "Unimplemented service classic_authenticate"):
                si.call("classic_authenticate")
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


class FormatTests(unittest.TestCase):
    def test_fields(self):
        si = Machine(elf=ELF)
        args, block, out = DATA + 64, DATA + 128, DATA + 161
        si.store(block, bytes(range(16)))
        for fmt, words, expected, size in (
                ("1H3", (0x101, 0x1234, 0xCDEF12), bytes.fromhex("01341212efcd"), 6),
                ("LB", (4, block), bytes(range(4)), 4),
                ("L1B", (2, 0xFE, block+3), bytes.fromhex("fe0304"), 3),
                ("lHB", (3, 0x1234, block+8), bytes.fromhex("03341208090a"), 6),
                ("AlB", (block, 3, block+8), bytes.fromhex("0001020304050308090a"), 10),
                ("C002c03", (block, block+8), bytes.fromhex("000108090a"), 5),
                ("1b03", (1, 2, 3, 4), bytes((1, 2, 3, 4)), 3)):
            si.store(DATA, fmt.encode() + b"\0")
            si.write(args, "I"*len(words), *words)
            si.store(out-1, b"[" + bytes(len(expected)) + b"]")
            self.assertEqual(si.call("packet_size", DATA, args), size)
            self.assertEqual(si.call("packet_encode", out, DATA, args), len(expected))
            self.assertEqual(si.load(out-1, len(expected)+2), b"[" + expected + b"]")
