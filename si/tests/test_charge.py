"""Compare the SI report and the charger event debounce thresholds."""

import unittest

from charging import Charging, DETECT, FULL_TIMER, INPUT_TIMER, LDO5V, LVCMP, SOURCE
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
