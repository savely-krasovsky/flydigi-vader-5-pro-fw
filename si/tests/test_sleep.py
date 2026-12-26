"""Verify SI low-power votes and the installed tick callbacks."""

import unittest

from context import TIMER
from kernel import DEADLINE, SCHEDULER, seed_scheduler
from machine import ELF
from sleep import SYSTEM, TIMERS, USB_IDLE, Sleep


class SleepTests(unittest.TestCase):
    def test_tick_callbacks(self):
        si = Sleep(elf=ELF)
        ops = si.register()
        self.assertEqual(si.read(ops, "9I"), (0, si.symbols["sleep_timeout"], 0,
                         si.symbols["tick_pause"], si.symbols["tick_resume"], 0, 0, 0, 0))
        seed_scheduler(si, (0,))
        si.write(SCHEDULER, "I", 2)
        si.write(DEADLINE, "I", 3)
        self.assertEqual(si.call("power_timeout", SYSTEM), 0)
        si.write(USB_IDLE, "I", 1)
        self.assertEqual(si.call("power_timeout", SYSTEM), 30000)
        si.call("power_suspend", SYSTEM, 30000)
        self.assertEqual(si.regs[TIMER], 64)
        si.call("power_resume", 29500)
        self.assertEqual(si.regs[TIMER], 65)
        self.assertEqual(si.call("power_timeout", SYSTEM), 10000)
        si.write(TIMERS, "I", 0x7000)
        self.assertEqual(si.call("power_timeout", SYSTEM), 0)
