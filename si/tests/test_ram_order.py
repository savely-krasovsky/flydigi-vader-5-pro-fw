"""Exercise the optional RAM observer with synthetic PI32v2 loads and stores."""

import unittest
from unittest.mock import patch

from pi32v2_emu.encoding import enc

from machine import DATA, DATA_SIZE, FLASH, Machine
from ram_order import ALIAS, OrderedCore


class RomBuffers(Machine):
    ordered_windows = ((64, 4), (72, 4), (88, 4))


class RamOrderTests(unittest.TestCase):
    @patch.dict("os.environ", SI_RAM_ORDER="1")
    def test_rom_buffer_boundaries(self):
        model = RomBuffers(app=bytes(DATA - FLASH + DATA_SIZE))
        model.store(60, bytes(range(16)))
        model.store(84, bytes(range(16)))
        model.copy(ALIAS + 66, 86, 10, 0)
        model.fill(73, 0x1a5, 4, 0)
        self.assertEqual(model.compare(ALIAS + 64, 72, 2, 0), 4 - 8)
        model.copy(64, 72, 0, 0)
        self.assertEqual(model.ram_order.take(), [
            ("memcpy source", 88, 4, bytes(range(4, 8))),
            ("memcpy destination", 66, 2, bytes((2, 3))),
            ("memcpy destination", 72, 4, bytes(range(8, 12))),
            ("memset", 73, 3, bytes((0xa5,)) * 3),
            ("memcmp left", 64, 2, bytes((4, 5))),
            ("memcmp right", 72, 2, bytes((8, 0xa5))),
        ])
        ram = model.ram_order
        self.assertEqual((ram.reads, ram.writes, ram.transfers), (0, 0, 6))

    @patch.dict("os.environ", SI_RAM_ORDER="1")
    def test_transient_rom_copy(self):
        a, b = (RomBuffers(app=bytes(DATA - FLASH + DATA_SIZE)) for _ in range(2))
        for model in (a, b):
            model.store(80, b"old" if model is a else b"odd")
            model.copy(64, 80, 3, 0)
            model.fill(64, 0, 3, 0)
        self.assertEqual(a.load(64, 4), b.load(64, 4))
        with self.assertRaisesRegex(AssertionError, "copy RAM access 0 memcpy destination at 0x41"):
            a.ram_order.check(b.ram_order, "copy")

    def test_host_access_and_alias(self):
        cpu = OrderedCore(((64, 4), (72, 4)))
        cpu.poke(60, bytes(range(20)))
        cpu.poke(ALIAS + 66, b"abcdefghi")
        expected = bytes(range(6)) + b"abcdefghi" + bytes(range(15, 20))
        self.assertEqual(cpu.peek(60, 20), expected)
        self.assertEqual(cpu.peek(ALIAS + 60, 20), expected)
        self.assertEqual(cpu.take(), [])

    def test_instructions_and_io(self):
        cpu = OrderedCore(((64, 4),))
        io = []
        cpu.set_mmio(lambda *args: io.append(args) or 13)
        cpu.poke(0, enc("st.b", b=1, d=0) + enc("ld.w", b=3, d=2) + enc("ld.w", b=4, d=5))
        cpu.set_reg(0, 0x1234)
        cpu.set_reg(1, ALIAS + 65)
        cpu.set_reg(3, 64)
        cpu.set_reg(4, 0x100000)
        self.assertEqual(cpu.run(3), 3)
        self.assertEqual((cpu.r[2], cpu.r[5]), (0x3400, 13))
        self.assertEqual(io, [(0x100000, 4, False, None)])
        self.assertEqual(cpu.take(), [("write", 65, 1, 0x34), ("read", 64, 4, 0x3400)])
        self.assertEqual((cpu.reads, cpu.writes), (1, 1))

    def test_transient_store(self):
        a, b = (OrderedCore(((64, 4),)) for _ in range(2))
        for cpu in (a, b):
            cpu.set_mmio(lambda *_: False)
            cpu.poke(0, enc("st.b", b=1, d=0) + enc("st.b", b=1, d=2))
            cpu.set_reg(1, 64)
            cpu.set_reg(0, int(cpu is a))
            cpu.run(2)
        self.assertEqual(a.peek(64, 4), b.peek(64, 4))
        with self.assertRaisesRegex(AssertionError, "sample RAM access 0"):
            a.check(b, "sample")
