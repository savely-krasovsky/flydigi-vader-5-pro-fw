"""The wake input gates both the display and the PA14 pulse."""

import unittest

from board_io import BoardIO, DISPLAY
from machine import ELF
from timers import COUNTERS


class StartupTests(unittest.TestCase):
    def test_io(self):
        si = BoardIO(elf=ELF)
        si.prepare_clock()
        si.start_board(0)
        self.assertEqual(si.read(DISPLAY, "I"), (0,))
        self.assertEqual(si.read(COUNTERS, "3I"), (0, 0, 2))
        self.assertEqual(si.regs[0x1E5000] & 0x4000, 0)
        self.assertEqual(si.regs[0x1E5008] & 0xC000, 0xC000)
        self.assertEqual(si.p33.regs[0x809A] & 3, 3)
        self.assertEqual(si.p33.regs[0x809C] & 3, 3)
        si.start_board(0xFFFF)
        self.assertEqual(si.read(DISPLAY, "I"), (1,))
        self.assertEqual(si.read(COUNTERS, "3I"), (0, 0, 2))

    def test_held(self):
        si = BoardIO(elf=ELF)
        si.pins[0] = 0
        self.assertFalse(any(si.call("board_wake_held") for _ in range(17)))
        si.pins[0] = 1 << 15
        self.assertFalse(si.call("board_wake_held"))
        si.pins[0] = 0
        self.assertEqual([si.call("board_wake_held") for _ in range(36)], ([0] * 17 + [1]) * 2)
