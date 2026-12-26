"""Pin routes and simultaneous charger events on the RTC interrupt."""

import unittest

from charging import FULL_TIMER, INPUT_TIMER
from machine import ELF
from wakeup import IRQ, RTC, Wakeup


class WakeTests(unittest.TestCase):
    def test_profile(self):
        si = Wakeup(elf=ELF)
        si.configure()
        self.assertEqual(si.p33.regs[0x90], 6)
        self.assertEqual(si.p33.regs[0x91], 4)
        self.assertEqual(si.p33.regs[0xC1], 15)
        self.assertEqual(si.p33.regs[0xC2], 56)
        self.assertTrue(si.regs[0x1E5008] & (1 << 15))
        self.assertTrue(si.regs[0x1E5100] & 64)
        si.p33.regs.update({0x93: 6, 0xA8: 2})
        self.assertEqual(si.call("wake_sources"), 2)

    def test_charger(self):
        si = Wakeup(elf=ELF)
        si.configure()
        si.regs[RTC] |= 1
        si.p33.regs.update({0xA8: 72, 0xA9: 7})
        for _ in range(2):
            si.interrupt(IRQ)
            self.assertEqual(si.read(INPUT_TIMER, "I"), (1,))
            self.assertEqual(si.read(FULL_TIMER, "I"), (2,))
        for reg in (0xA1, 0xA2, 0xA3):
            self.assertTrue(si.p33.regs[reg] & 64)
