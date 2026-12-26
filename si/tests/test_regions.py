"""Exercise static control-flow checks with synthetic PI32v2 instructions."""

import unittest

from pi32v2_emu import Core
from pi32v2_emu.encoding import TABLE, enc

from diff import byte_ranges
from research.regions import branch_target, implementation_map, switch_table


class RegionTests(unittest.TestCase):
    def test_branch(self):
        self.assertEqual(branch_target(100, TABLE["call.l"], enc("call.l", n=7)), 118)
        self.assertEqual(branch_target(100, TABLE["call.l"], enc("call.l", n=(1 << 22)-4)), 96)
        self.assertEqual(branch_target(0x1FFFFFC, TABLE["call.l"], enc("call.l", n=2)), 4)

    def test_switch(self):
        cpu = Core()
        cpu.map(0, 256)
        cpu.poke(32, bytes([5, 2, 7, 0]))
        self.assertEqual(switch_table(cpu, 32, 128, 1), (36, {36, 42, 46}))
        cpu.poke(32, bytes([5, 0, 3, 0, 5, 0]))
        self.assertEqual(switch_table(cpu, 32, 128, 2), (38, {38, 42}))
        for invalid in (bytes([0, 1]), bytes([2, 0, 1, 0]), bytes([255, 1])):
            cpu.poke(32, invalid)
            with self.assertRaises(AssertionError):
                switch_table(cpu, 32, 128, 1)

    def test_implementation_map(self):
        rows = [{"provider": "c", "offset": 4, "size": 6},
                {"provider": "sdk", "offset": 10, "size": 2},
                {"provider": None, "offset": 12, "size": 2}]
        # Exclude an embedded table at [6,8), even inside a C span.
        code = {4, 5, 8, 9, 10, 11, 12, 13}
        offsets = implementation_map(rows, code)
        self.assertEqual(offsets["c"], {4, 5, 8, 9})
        self.assertEqual(offsets["sdk"], {10, 11})
        with self.assertRaises(AssertionError):
            implementation_map(rows + [rows[0]], code)

    def test_ranges(self):
        self.assertEqual(byte_ranges(set()), [])
        self.assertEqual(byte_ranges({1, 2, 3, 5, 8, 9}), [[1, 4], [5, 6], [8, 10]])
