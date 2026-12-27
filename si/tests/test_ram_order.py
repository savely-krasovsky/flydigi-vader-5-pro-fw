"""Exercise the optional RAM observer with synthetic PI32v2 loads and stores."""

import unittest

from pi32v2_emu.encoding import enc

from ram_order import ALIAS, OrderedCore


class RamOrderTests(unittest.TestCase):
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
