"""Check register lifetimes, control flow and R3 assembly without a factory image."""

from struct import pack
import unittest

from pi32v2_emu.encoding import enc
from tools.host_schedule import allocate, host_assembly, place_events
from tools.task_assembly import Line, encode, parse


class HostScheduleTests(unittest.TestCase):
    def test_native_build_for_different_input(self):
        source = ["host_task:", "call task_wait", ".cfi_endproc"]
        self.assertIsNone(host_assembly(source))
        self.assertFalse(parse(source[:-1]))
        self.assertFalse(parse(source + [".section .rodata", ".byte 1"]))
        self.assertFalse(parse(source + [".section .debug_line", ".globl helper"]))
        self.assertEqual(parse(source + [".section .debug_line", ".byte 1"]),
                         list(map(Line, source)))

    def test_peer_temporaries_and_spilled_addresses(self):
        lines = list(map(Line, [
            "[sp+16] = r9", "[sp+12] = r12", "[sp+24] = r0", "[sp+28] = r0",
            "r5 = r11 + 5374", "r12 = 0", "r5 += 38", "r12 = r12 + 1",
            "r9 = b[sp+76] (u)", "r1 = r5", "r8 = [sp+20]", "r9 = [sp+16]",
            "r12 = [sp+12]", "r3 = [sp+24]", "r0 = [sp+28]",
        ]))
        allocate(lines)
        self.assertEqual([line.text for line in lines], [
            "[sp+16] = r12", "[sp+12] = r13", "[sp+28] = r0", "[sp+24] = r0",
            "r12 = r11 + 5374", "r4 = 0", "r12 = r12 + 38", "r4 += 1",
            "r13 = b[sp+76] (u)", "r1 = r12", "r8 = [sp+20]", "r12 = [sp+16]",
            "r13 = [sp+12]", "r3 = [sp+28]", "r0 = [sp+24]",
        ])

    def test_message_table_references_survive_block_placement(self):
        table = ["tbb [r0]", ".T:", ".byte (.LBB7-.T)/2", ".byte (.LBB4-.T)/2", "goto .wait"]
        acl = [".LBB4:", "call host_acl", "goto .wait"]
        event = [".LBB7:", "call buffer_pop", "goto .wait"]
        release = [".LBB8:", "r0 = r6", "call classic_release_acl"]
        lines = list(map(Line, table + acl + event + release))
        place_events(lines)
        self.assertEqual([line.text for line in lines], table + event + acl + release)
        for block in (table, acl, event):
            block[-1] = "r1 = 1"
            with self.assertRaises(ValueError):
                place_events(list(map(Line, table + acl + event + release)))
            block[-1] = "goto .wait"

    def test_wide_spill_and_counted_predicate(self):
        block = ["[sp+12] = r13", "ifs (r1 >= 0) {", "r2 = 8", "r2 += 1", "}",
                 "r13 = [sp+12]", "[r0+0] += 1"]
        code = list(encode(list(map(Line, block))))

        def words(directive):
            data = directive.split(";")[0].strip().removeprefix(".short ")
            return b"".join(pack("<H", int(word, 0)) for word in data.split(", "))

        self.assertEqual(words(code[0]), enc("st.w.sp.l", r=13, n=3))
        self.assertEqual(words(code[1]), enc("ifs.ge.ri.s12", r=1, n=0, t=1, e=0))
        self.assertEqual(words(code[3]), enc("add.ri.u5", r=2, n=1))
        self.assertEqual(words(code[4]), enc("ld.w.sp.l", r=13, n=3))
        self.assertEqual(words(code[5]), enc("rmw.add.s12", r=0, n=0, m=1))
