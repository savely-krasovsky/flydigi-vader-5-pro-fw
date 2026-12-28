"""Check PI32v2 register-block predication independently of the reference image."""

import unittest
from struct import pack
from unittest.mock import patch

from elftools.elf.elffile import ELFFile
from pi32v2_emu.encoding import enc

from machine import ELF
from tools.predicate import assemble_line, assemble_step, predicate
from tools.relocations import verify_step


def words(line):
    directive, _ = line.strip().split(" ; ")
    return b"".join(pack("<H", int(word, 0)) for word in directive.removeprefix(".short ").split(", "))


class PredicateTests(unittest.TestCase):
    branch = "if (r13 != -24) goto .LBB2_9\n"
    target = ".LBB2_9:\n"
    shift = "r2 = r11 << 3\n"
    divide = "r8 = r2 / r0 (s)\n"

    def test_compare_and_length_come_from_the_compiler(self):
        for length in range(1, 5):
            body = [".Ltmp6:\n", "\t.loc\t1 2 3\n", ";APP\n", "\n"]
            body += ([self.shift, self.divide] * 2)[:length]
            lines = [self.branch, *body, self.target]
            predicate(lines)
            self.assertEqual(words(lines[0]), enc("if.eq.ri.s12", r=13, n=4096-24, t=length-1, e=0))
            self.assertEqual(lines[1:], [*body, self.target])

    def test_reject_unexpected_control_flow_or_instruction(self):
        valid = [self.branch, self.shift, self.target]
        for lines in ([], valid * 2, valid[:-1], [self.branch, self.target],
                      [self.branch, *[self.shift] * 5, self.target],
                      [self.branch.replace("-24", "2048"), self.shift, self.target],
                      [self.branch.replace("-24", "-2049"), self.shift, self.target]):
            with self.subTest(lines=lines), self.assertRaises(ValueError):
                predicate(lines)
        for line in ("goto .LBB2_9", ".LBB2_8:", ".short 0", "r1 = [r0]", "r2 = r1 << 2 || r4 = r5"):
            with self.subTest(line=line), self.assertRaises(ValueError):
                predicate([self.branch, self.shift, line, self.target])

    def test_round_trip(self):
        self.assertEqual(words(assemble_line("r6 += 31")), enc("add.ri.u5", r=6, n=31))
        self.assertEqual(words(assemble_line("r5 += r11")), enc("add.rr", d=5, s=11))
        for line in ("r8 += 9", "r6 += 32", "r2 = r8 + 2"):
            self.assertEqual(assemble_line(line), line)
        self.assertEqual(assemble_line(".cfi_offset rets, -4"), "\t.cfi_offset 17, -4\n")
        self.assertEqual(assemble_line(".cfi_offset r9, -28"), "\t.cfi_offset 9, -28\n")

    def test_local_release_requires_one_jump_and_a_measured_prefix(self):
        jump = "goto track_release\n"
        body = [self.branch, self.divide, self.target]
        self.assertIn("goto (track_load_step-42)", assemble_step([jump, *body], 42))
        for size, count in ((0, 1), (11, 1), (42, 0), (42, 2)):
            with self.assertRaises(ValueError):
                assemble_step([jump] * count + body, size)

    def test_verify_actual_short_jump(self):
        with open(ELF, "rb") as stream:
            elf = ELFFile(stream)
            verify_step(elf)
            with patch("pi32v2_emu.encoding.enc", return_value=bytes(2)):
                with self.assertRaisesRegex(ValueError, "does not reach track_release"):
                    verify_step(elf)
