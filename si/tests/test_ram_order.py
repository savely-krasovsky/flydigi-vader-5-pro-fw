"""Exercise the optional RAM observer with synthetic PI32v2 loads and stores."""

import unittest
from struct import pack
from unittest.mock import Mock, patch

from pi32v2_emu.encoding import enc

from diff_kernel import KernelPair
from machine import DATA, DATA_SIZE, FLASH, Machine
from ram_order import ALIAS, OrderedCore, PointerBindings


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


class PointerTests(unittest.TestCase):
    def setUp(self):
        self.targets = PointerBindings()
        self.targets.bind(64, 0x1e000c0, 0x1e00120)
        self.targets.bind(ALIAS + 64, 0x1e000d0, 0x1e00130)

    def test_only_complete_known_fields(self):
        original = pack("<3I", 0x1e000c0, 0x1e000d0, 0x1e000c0)
        linked = pack("<3I", 0x1e000c0, 0x1e00130, 0x1e000c0)
        self.assertEqual(self.targets.expected(ALIAS + 60, original), linked)
        self.assertEqual(self.targets.expected(60, original[:7]), original[:7])
        self.assertEqual(self.targets.expected(65, original[5:]), original[5:])
        self.assertEqual(self.targets.expected(64, b"data"), b"data")
        with self.assertRaises(ValueError):
            self.targets.bind(64, 0x1e000d0, 0x1e00120)

    def test_ordered_pointer_stores_and_rom_spans(self):
        a, b = (OrderedCore(((64, 8),)) for _ in range(2))
        for original, linked in ((0x1e000c0, 0x1e00120), (0x1e000d0, 0x1e00130)):
            a.events.append(("write", 64, 4, original))
            b.events.append(("write", 64, 4, linked))
            a.transfer("memcpy source", 64, pack("<II", original, 7))
            b.transfer("memcpy source", ALIAS + 64, pack("<II", linked, 7))
        a.check(b, "installed", self.targets)

        for wrong in (0x1e000c0, 0x1e00130, 0):
            for cpu, value in ((a, 0x1e000c0), (b, wrong)):
                cpu.events.extend([("write", 64, 4, value), ("write", 64, 4, 0)])
            with self.assertRaisesRegex(AssertionError, "target RAM access 0"):
                a.check(b, "target", self.targets)
        a.transfer("memcpy source", 64, pack("<II", 0x1e000c0, 0x1e000c0))
        b.transfer("memcpy source", 64, pack("<II", 0x1e00120, 0x1e00120))
        with self.assertRaisesRegex(AssertionError, "source at 0x44"):
            a.check(b, "adjacent", self.targets)

    def test_linked_arguments_and_results(self):
        class Echo:
            symbols = {"handler": 0x1e00120}

            def __init__(self, **kwargs):
                pass

            def call(self, name, address, *, budget):
                return address

        pair = KernelPair("application.elf", b"", (), Echo)
        target = pair.bind_pointer(64, 0x1e000c0, "handler")
        with patch.object(pair, "check"):
            self.assertEqual(pair.call("echo", 12, target, result=target), target.original)
            with self.assertRaises(AssertionError):
                pair.call("echo", 12, target.original, result=target)
            with self.assertRaises(AssertionError):
                pair.call("echo", 12, target, result=True)
        with self.assertRaises(AssertionError):
            KernelPair("layout.elf", b"", (), Echo).address(0x1e000c0, "handler")

    def test_table_window_compares_both_locations(self):
        pair = KernelPair("application.elf", b"", (), lambda **_: Mock(ram_order=None))
        for cpu in pair.both:
            cpu.cpu.get_reg.return_value = 0
        location = pair.address(0x1e000c0, 0x1e00120)
        pair.windows = ((location, 8),)
        pair.bind_pointer(location.original, 0x1e000d0, 0x1e00130)
        pair.factory.load.return_value = pack("<II", 0x1e000d0, 7)
        pair.rebuilt.load.return_value = pack("<II", 0x1e00130, 7)
        pair.check("table")
        pair.factory.load.assert_called_once_with(location.original, 8)
        pair.rebuilt.load.assert_called_once_with(location.linked, 8)
        pair.rebuilt.load.return_value = pair.factory.load.return_value
        with self.assertRaisesRegex(AssertionError, "table RAM at 0x1e000c0"):
            pair.check("table")
