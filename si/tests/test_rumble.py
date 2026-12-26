"""Motor startup, quiet intervals and reporting to Main."""

import unittest

from board import CONTROLLER, packet
from machine import ELF
from rumble import Feedback, LATCHES, LEVELS, PROFILE


class RumbleTests(unittest.TestCase):
    def setUp(self):
        self.si = Feedback(elf=ELF)
        self.si.write(PROFILE, "B", 184)
        self.si.write(CONTROLLER + 92, "B", 18)

    def test_channels(self):
        si = self.si
        self.assertEqual(si.call("rumble_update", 47, 6), 204)
        for tick in range(11):
            levels = (204 if tick < 10 else 88, 204 if tick < 5 else 55)
            self.assertEqual(si.read(LEVELS, "BB"), levels)
            self.assertEqual(si.transfer(packet(0x24))[12:14], bytes(levels))
            si.advance()
        si.call("rumble_update", 0, 0)
        for _ in range(3):
            si.advance()
            self.assertEqual(si.read(LEVELS, "BB"), (88, 55))
        si.advance()
        self.assertEqual(si.read(LEVELS, "BB"), (0, 0))
        self.assertEqual(si.read(LATCHES, "B3xB"), (0, 0))
        self.assertEqual(si.transfer(packet(0x24))[12:14], bytes(2))

    def test_override(self):
        si = self.si
        si.call("rumble_override", 184)
        for _ in range(100):
            si.advance()
        self.assertEqual(si.read(LEVELS, "BB"), (0, 0))
        self.assertEqual(si.read(LATCHES + 8, "B"), (1,))
        si.advance()
        self.assertEqual(si.read(LATCHES + 8, "B"), (0,))
