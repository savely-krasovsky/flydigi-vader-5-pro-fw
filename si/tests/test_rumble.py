"""Motor startup, quiet intervals and reporting to Main."""

import unittest

from board import CONTROLLER, Board, packet
from machine import ELF
from rumble import LATCHES, LEVELS, PROFILE


class RumbleTests(unittest.TestCase):
    def setUp(self):
        self.si = Board(elf=ELF)
        self.si.write(PROFILE, "B", 184)
        self.si.write(CONTROLLER + 92, "B", 18)
        self.si.write(CONTROLLER + 444, "B", 1)  # HID ready

    def test_channels(self):
        si = self.si
        self.assertEqual(si.call("rumble_update", 47, 6), 204)
        for tick in range(11):
            levels = (204 if tick < 10 else 88, 204 if tick < 5 else 55)
            self.assertEqual(si.read(LEVELS, "BB"), levels)
            self.assertEqual(si.transfer(packet(0x24))[12:14], bytes(levels))
            si.call("gamepad_service", budget=180000)
        si.call("rumble_update", 0, 0)
        for _ in range(3):
            si.call("gamepad_service", budget=180000)
            self.assertEqual(si.read(LEVELS, "BB"), (88, 55))
        si.call("gamepad_service", budget=180000)
        self.assertEqual(si.read(LEVELS, "BB"), (0, 0))
        self.assertEqual(si.read(LATCHES, "B3xB"), (0, 0))
        self.assertEqual(si.transfer(packet(0x24))[12:14], bytes(2))

    def test_override(self):
        si = self.si
        si.call("rumble_override", 184)
        for _ in range(100):
            si.call("gamepad_service", budget=180000)
        self.assertEqual(si.read(LEVELS, "BB"), (0, 0))
        self.assertEqual(si.read(LATCHES + 8, "B"), (1,))
        si.call("gamepad_service", budget=180000)
        self.assertEqual(si.read(LATCHES + 8, "B"), (0,))

    def test_switch_transport(self):
        from board import INPUT

        for wired in (False, True):
            si = Board(elf=ELF)
            si.write(PROFILE, "B", 184)
            si.write(CONTROLLER + 520, "B", wired)
            # Both transports recognize this special right channel and
            # change the working copy of its amplitude to 170.
            prefix = b"" if wired else bytes(9)
            frame = bytes([16, 5, 128, 56, 0, 0, 194, 0, 15, 0])
            si.store(INPUT, prefix + frame)
            si.call("switch_rumble_receive", INPUT)
            self.assertEqual(si.load(INPUT, len(prefix + frame)), prefix + frame)
            self.assertEqual(si.read(CONTROLLER + 811, "B"), (170,))
            self.assertEqual(si.read(LEVELS, "BB"), (204 if wired else 0, 204))
            self.assertEqual(si.read(CONTROLLER + 30, "BB"), (20 if wired else 0, 20))
