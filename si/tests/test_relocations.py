"""Use the emulator's encoder to check how the offline build validates PI32v2 relocations."""

import unittest
from struct import pack
from unittest.mock import patch

from elftools.elf.elffile import ELFFile
from pi32v2_emu.encoding import enc

from machine import ELF
from tools.relocations import ABS32, LONG_JUMP_23M2, MOV_ABS32, destination, verify


class RelocationTests(unittest.TestCase):
    def test_signed_halfword_branches_and_pc_wrap(self):
        for kind in ("call.l", "goto.l"):
            for pc, distance, target in ((0x300, -4, 0x2fc), (0x1fffffc, 16, 32),
                                         (0x40, -64, 0x1ffffc4), (0x1e000c0, 0, 0x1e000c4)):
                with self.subTest(kind=kind, pc=pc):
                    code = enc(kind, n=distance & 0x3fffff)
                    self.assertEqual(destination(LONG_JUMP_23M2, pc, bytes(6) + code, 6), target)

    def test_addresses(self):
        target = 0x1e1a234
        for code in (enc("li.u32", r=7, n=target), enc("li.sr_u32", s=5, n=target)):
            self.assertEqual(destination(MOV_ABS32, 0x404, code, 0), target)
        self.assertEqual(destination(ABS32, 0x408, pack("<II", 0, target), 4), target)

    def test_bad_relocation(self):
        for kind, data, offset in ((ABS32, bytes(4), -1), (ABS32, bytes(4), 1),
                                   (MOV_ABS32, bytes(5), 0), (MOV_ABS32, bytes(6), 0),
                                   (LONG_JUMP_23M2, bytes(4), 0), (100, bytes(8), 0)):
            with self.assertRaises(ValueError):
                destination(kind, 0x200, data, offset)

    def test_reject_wrong_destination_in_linked_code(self):
        # Override only the decoded result. Leave the linked file unchanged.
        def wrong(*args):
            return destination(*args) ^ 2

        with open(ELF, "rb") as stream, patch("tools.relocations.destination", wrong):
            with self.assertRaisesRegex(ValueError, "refers to"):
                verify(ELFFile(stream))
