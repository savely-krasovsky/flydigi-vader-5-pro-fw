"""Capture the HCI commands emitted for each supported connection type."""

import unittest

from board import Board, CONTROLLER
from machine import ELF


class CommandTests(unittest.TestCase):
    def test_create(self):
        si = Board(elf=ELF)
        si.store(CONTROLLER+626, bytes.fromhex("102030405060"))
        for mode, params in ((15, "18cc010033e401"), (19, "18330000000001"),
                             (18, "06330000000001"), (20, "06330000000001")):
            si.write(CONTROLLER+92, "B", mode)
            si.write(CONTROLLER+328, "I", 0xFFFFFFFF)
            self.assertEqual(si.call("bluetooth_connect"), 16)
            self.assertEqual(si.read(CONTROLLER+328, "I"), (0xFFEFFFFF,))
            packet = bytes.fromhex("05040d 605040302010 " + params)
            self.assertEqual(si.events, [("hci", 1, packet)])

    def test_command_fields(self):
        class SingleStepBoard(Board):
            def run(self, count):
                # Force every call to a ROM or transport hook onto a chunk boundary.
                return super().run(1)

        si = SingleStepBoard(elf=ELF)
        si.store(0x18030, b"Adv")
        si.store(0x18010, b"1LV\0")
        si.write(0x18000, "II", 0x2008, 0x18010)
        self.assertEqual(si.call("hci_command", 0x18000, 3, 3, 0x18030), 7)
        self.assertEqual(si.events, [("hci", 1, bytes.fromhex("08200403") + b"Adv")])
