"""Exercise static control-flow checks with synthetic PI32v2 instructions."""

import unittest

from pi32v2_emu import Core
from pi32v2_emu.encoding import TABLE, enc

from factory_code import branch_target, coverage_by_area, switch_table
from machine import DATA, FLASH
from trace_slots import byte_ranges, parallel_slots
from research.regions import (code_range_coverage, compare_calls, compare_instructions,
                              direct_calls, execution_gaps,
                              file_inventory, implementation_map, open_code)


class RegionTests(unittest.TestCase):
    def test_standalone_areas(self):
        areas = {"RAM": {10, 11}, "Flash": {0, 1, 2, 3, 6, 7}}
        traced = {0, 1, 2, 3}
        result = coverage_by_area(areas, traced, {2, 3})
        self.assertEqual(result["Flash"], dict(bytes=6, visited=4, parallel_bytes=2,
                                               unvisited_ranges=[[6, 8]]))
        self.assertEqual(result["RAM"]["unvisited_ranges"], [[10, 12]])
        with self.assertRaisesRegex(AssertionError, "outside"):
            coverage_by_area(areas, traced | {4}, set())
        with self.assertRaisesRegex(AssertionError, "parallel"):
            coverage_by_area(areas, traced, {6})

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

    def test_direct_calls(self):
        cpu = Core()
        cpu.map(0, 256)
        body = (enc("call.s", n=2) + enc("tbb", x=1) + bytes([1, 0]) +
                enc("call.r", x=4) + enc("call.l", n=7))
        cpu.poke(32, body)
        self.assertEqual(direct_calls(cpu, 32, len(body)), [(0, 38), (8, 58)])
        with self.assertRaises(AssertionError):
            direct_calls(cpu, 32, len(body) - 2)

    def test_call_order(self):
        original = [(0, 10), (4, 10), (10, 12), (14, 14), (18, 16)]
        built = [(0, 10), (2, 12), (4, 10), (12, 10), (14, 14)]
        self.assertEqual(compare_calls(original, built),
                         dict(original=5, built=5, shared=4, ordered=3, same_offset=3))
        self.assertEqual(compare_calls(original, []),
                         dict(original=5, built=0, shared=0, ordered=0, same_offset=0))

    def test_register_changes(self):
        a, b = Core(), Core()
        for cpu, reg, table in ((a, 2, 1), (b, 3, 2)):
            cpu.map(0, 256)
            body = (enc("ld.w", b=reg, d=1) + enc("ld.w", b=1, d=reg, n=reg) +
                    enc("add.s14.rri", r=reg, s=reg, n=11) + enc("tbb", x=4) + bytes([1, table]) +
                    enc("call.r", x=reg) + enc("call.l", n=reg))
            cpu.poke(32, body)
        # Exclude the table, a mixed register/immediate change and a new call target.
        self.assertEqual(compare_instructions(a, b, 32, len(body)),
                         dict(original=6, built=6, same_form=6, identical=1,
                              register_only=3, register_bytes=4))

    def test_code_ranges_exclude_data_and_do_not_count_partial_traces_as_complete(self):
        rows = [dict(section="jumper", offset=0, size=6),
                dict(section="data", offset=6, size=2),
                dict(section="partial", offset=8, size=4),
                dict(section="cold", offset=12, size=4)]
        # The jump table occupies bytes 2..5. The final pair belongs to no range.
        code = {0, 1, *range(8, 18)}
        reached = {0, 1, 8, 9, 16, 17}
        self.assertEqual(code_range_coverage(rows, code, reached),
                         dict(total=3, reached=2, complete=1, missed=["cold"]))

    def test_open_code(self):
        rows = [dict(section="small", offset=0, size=2, status="unplaced", different_bytes=None),
                dict(section="identical", offset=2, size=2, status="exact", different_bytes=0),
                dict(section="table", offset=4, size=4, status="bytes", different_bytes=1),
                dict(section="loop", offset=8, size=8, status="size", different_bytes=None)]
        code = {0, 1, 2, 3, 8, 9, 10, 11, 14, 15}
        self.assertEqual(open_code(rows, code, code - {0, 1}), [
            dict(**rows[3], instruction_bytes=6, visited=6),
            dict(**rows[0], instruction_bytes=2, visited=0),
        ])

    def test_file_inventory(self):
        # The switch table belongs to a matched function, unlike the
        # alignment after it. A zero-filled RAM object owns the last byte.
        app = bytes([1, 2, 3, 4, 0x80, 0, 5, 6, 7, 8, 0, 0])
        rows = [dict(offset=0, size=4, status="exact"), dict(offset=6, size=2, status="size"),
                dict(offset=8, size=2, status="exact")]
        code = {0, 1, 4, 5, 6, 7}
        parts = file_inventory(app, rows, code, {2, 3}, {11})
        self.assertEqual(parts["function_code"], dict(bytes=4, exact=2))
        self.assertEqual(parts["data"], dict(bytes=2, exact=2))
        self.assertEqual(parts["inline_tables"], dict(bytes=2, exact=2))
        self.assertEqual(parts["unassigned_code"],
                         dict(bytes=2, exact=0, nonzero=1, ranges=[[4, 6]]))
        self.assertEqual(parts["unassigned_data"]["ranges"], [[10, 11]])
        self.assertEqual(parts["copied_zeros"]["ranges"], [[11, 12]])
        for invalid in (rows + rows[:1], rows + [dict(offset=10, size=4, status="exact")]):
            with self.assertRaises(AssertionError):
                file_inventory(app, invalid, code, {2, 3}, {11})
        with self.assertRaises(AssertionError):
            file_inventory(app, rows, code, {2, 3}, {8})
        with self.assertRaises(AssertionError):
            file_inventory(app, rows, code, {2, 3}, {len(app)})
        with self.assertRaises(AssertionError):
            file_inventory(app, rows, code | {-1}, {2, 3}, {11})
        with self.assertRaises(AssertionError):
            file_inventory(app[:-1] + b"\x01", rows, code, {2, 3}, {11})
        with self.assertRaises(AssertionError):
            file_inventory(app, rows, code, {1, 2}, {11})

    def test_unassigned_data(self):
        # An unclaimed SDK byte may be nonzero. Only the guard and private window must be zero.
        app = bytes([0, 0, 7, 0, 0, 0])
        parts = file_inventory(app, [], {1}, set(), {5}, guard={0}, private={3, 4})
        data = parts["unassigned_data"]
        self.assertEqual(data["bytes"], 4)
        self.assertEqual(data["parts"], {
            "data_guard": dict(bytes=1, nonzero=0, ranges=[[0, 1]]),
            "private_window": dict(bytes=2, nonzero=0, ranges=[[3, 5]]),
            "other": dict(bytes=1, nonzero=1, ranges=[[2, 3]]),
        })
        for invalid in ({0}, {1}, {2}, {5}, {6}):
            with self.subTest(invalid=invalid), self.assertRaises(AssertionError):
                file_inventory(app, [], {1}, set(), {5}, guard={0}, private=invalid)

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

    def test_execution_gaps(self):
        rows = [
            dict(section="entry", provider="assembly", offset=0, size=8, status="exact"),
            dict(section="switch", provider="c", offset=8, size=12, status="size"),
            dict(section="data", provider="c", offset=20, size=4, status="exact"),
            dict(section="handler", provider=None, offset=26, size=4, status="unplaced"),
        ]
        # Inline table at [12,16), data at [20,24), unassigned slot at [24,26).
        code = set(range(30)) - set(range(12, 16)) - set(range(20, 24))
        visited = {0, 1, 10, 11, 26, 27, 28, 29}
        gaps = execution_gaps(rows, code, visited)
        self.assertEqual(gaps, [
            dict(section="switch", provider="c", status="size", bytes=6,
                 ranges=[[8, 10], [16, 20]]),
            dict(section=None, provider=None, status="unassigned", bytes=2, ranges=[[24, 26]]),
            dict(section="entry", provider="assembly", status="exact", bytes=6, ranges=[[2, 8]]),
        ])
        self.assertEqual(execution_gaps(rows, code, code), [])

    def test_parallel_trace(self):
        cpu = Core()
        cpu.map(0, 128)
        cpu.map(FLASH, 128)
        pair = enc("add.s14.rri.p", d=0, s=1, n=7) + enc("add.rr", d=2, s=0)
        for start, offset in ((FLASH, 0), (0, DATA-FLASH)):
            cpu.poke(start, pair)
            cpu.pc = start
            cpu.set_reg(0, 3)
            cpu.set_reg(1, 4)
            cpu.set_reg(2, 5)
            count, rows = cpu.run_raw_trace(1)
            self.assertEqual((count, rows[0], cpu.pc), (1, start, start+len(pair)))
            # The second addition sees the first slot's old destination.
            self.assertEqual((cpu.r[0], cpu.r[2]), (11, 8))
            traced = set(range(offset, offset+4))
            self.assertEqual(parallel_slots(cpu, traced), {offset+4, offset+5})
            self.assertEqual(parallel_slots(cpu, traced | {offset+4, offset+5}), set())
            with self.assertRaises(AssertionError):
                parallel_slots(cpu, {offset, offset+1})

    def test_predicated_pair(self):
        # JieLi 20260730.1 emits two then steps and one else step. The
        # store in the first step reads r0 before the parallel increment.
        code = (enc("if.eq.rr", r=2, s=3, t=1, e=1) +
                enc("add.s14.rri.p", d=0, s=0, n=7) + enc("st.b", b=1, d=0) +
                enc("li.u8", r=4, n=7) + enc("li.u8", r=4, n=8))
        for match, expected in ((True, (12, 5, 7)), (False, (5, 0, 8))):
            cpu = Core()
            cpu.map(0, 128)
            cpu.poke(0, code)
            cpu.set_reg(0, 5)
            cpu.set_reg(1, 64)
            cpu.set_reg(2, int(not match))
            cpu.run(4)
            self.assertEqual(cpu.pc, len(code))
            self.assertEqual((cpu.r[0], cpu.peek(64, 1)[0], cpu.r[4]), expected)

    def test_ranges(self):
        self.assertEqual(byte_ranges(set()), [])
        self.assertEqual(byte_ranges({1, 2, 3, 5, 8, 9}), [[1, 4], [5, 6], [8, 10]])
