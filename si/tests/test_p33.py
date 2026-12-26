"""Register side effects observed through the PI32v2 SPI controller."""

import unittest

from board import Board
from machine import ELF
from memory import Memory
from p33 import DATA


class PowerTests(unittest.TestCase):
    def test_rtc_bank(self):
        si = Memory(elf=ELF)
        si.p33.latency = 4
        si.call("p33_write", 0x398, 0xB3)
        si.call("p33_write", 0x8398, 1)
        si.call("p33_update", 0x398, 4, 2, 0xFD)
        self.assertEqual(si.call("p33_read", 0x8398), 1)
        self.assertEqual(si.p33.regs, {0x398: 0x93, 0x8398: 1})
        self.assertEqual([v for a, v in si.p33.accesses if a == DATA],
                         [3, 0x98, 0xB3, 3, 0x98, 1, 0x83, 0x98, 0x5E,
                          3, 0x98, 0x93, 0x83, 0x98, 0x5E])

    def test_reset(self):
        si = Board(elf=ELF)
        si.p33.regs[0xA0] = 0xA5
        si.call("p33_reset")
        self.assertEqual(si.events, [("reset",)])
        self.assertEqual(si.p33.regs[0xA0], 0xB5)
