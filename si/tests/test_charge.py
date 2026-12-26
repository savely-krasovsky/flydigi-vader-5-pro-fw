"""Compare the SI report and the charger event debounce thresholds."""

import unittest

from charging import Charging, DETECT, FULL_TIMER, INPUT_POWER, INPUT_TIMER, LDO5V, LVCMP, SOURCE
from machine import ELF


class ChargeTests(unittest.TestCase):
    def setUp(self):
        self.si = Charging(elf=ELF)
        self.si.prepare(off_filter=3)

    def test_power(self):
        si = self.si
        si.p33.regs[LVCMP] = DETECT
        si.call("charger_input_wake")
        for _ in range(50):
            si.poll()
        self.assertEqual(si.link(), 0)
        si.poll()
        self.assertEqual(si.events, [("charge", 4), ("charge", 0)])
        self.assertEqual(si.read(INPUT_TIMER, "I"), (0,))
        self.assertEqual(si.link(), 1)
        self.assertEqual(si.link(flags=128), 1)
        self.assertEqual(si.link(flags=128, state=1), 2)

        si.p33.regs[LVCMP] = 0
        si.call("charger_input_wake")
        si.poll()
        self.assertEqual(si.link(), 0)
        for _ in range(12):
            si.poll()
        self.assertEqual(si.events, [])
        si.poll()
        self.assertEqual(si.events, [("charge", 1), ("charge", 5)])

    def test_keep(self):
        si = self.si
        si.p33.regs[LDO5V] = DETECT
        si.call("charger_input_wake")
        for _ in range(51):
            si.poll()
        self.assertEqual(si.events, [("charge", 3)])
        self.assertEqual(si.link(), 0)

    def test_full(self):
        si = self.si
        si.p33.regs.update({LVCMP: DETECT, SOURCE: 64})
        si.call("charger_full_wake")
        for _ in range(25):
            si.poll()
        self.assertEqual(si.events, [])
        si.poll()
        self.assertEqual(si.events, [("charge", 2)])
        self.assertEqual(si.read(FULL_TIMER, "I"), (0,))


class ChargerStartupTests(unittest.TestCase):
    def test_detection(self):
        from charger_start import BOARD_CHARGER, ONLINE, ChargerStart

        for count in (0, 5, 6, 20):
            si = ChargerStart(elf=ELF)
            self.assertEqual(si.read(BOARD_CHARGER, "6BH"), (1, 0, 8, 4, 0, 0, 100))
            si.prepare([0] * (20 - count) + [1] * count, 15)
            si.call("charger_start", 0, BOARD_CHARGER, budget=30000)
            self.assertEqual(si.periods, [24000] * 20)
            self.assertEqual(si.p33.regs[0x1B], 8)
            self.assertEqual(si.p33.regs[0x1C], 64)
            self.assertEqual(si.p33.regs[0x90] & 128, 0)
            self.assertEqual(si.read(ONLINE, "BB"), (int(count >= 6), 1))
            self.assertEqual(si.read(INPUT_TIMER, "I"), (int(count >= 6),))
            self.assertEqual(si.p33.regs[0x18] & 64, 64 if count < 6 else 0)
            self.assertEqual(si.read(INPUT_POWER, "B"), (0,))
