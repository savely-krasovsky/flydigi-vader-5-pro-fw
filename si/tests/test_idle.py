"""Tick recovery and the idle thread in the standalone ELF."""

import unittest

from context import ELAPSED, JIFFIES, TIMER, Contexts
from idle import Startup
from kernel import TICKS
from machine import ELF


class IdleTests(unittest.TestCase):
    def test_cleanup(self):
        si = Startup(elf=ELF)
        si.boot()
        si.exit_task()
        si.wake_before_deadline()
        si.wake()

    def test_elapsed_time(self):
        si = Contexts(elf=ELF)
        si.regs[TIMER + 4] = 120
        si.call("tick_pause", 0, 10000)
        self.assertEqual(si.regs[TIMER], 64)
        si.call("tick_resume", 0, 10000)
        self.assertEqual(si.read(JIFFIES, "I"), (11,))
        self.assertEqual(si.read(TICKS, "I"), (1,))
        self.assertEqual(si.read(ELAPSED, "I"), (0,))
        cycles = (96000000 * 10000 & 0xFFFFFFFF) // 1000000
        self.assertEqual(si.regs[TIMER + 4], 120 + cycles)
        self.assertEqual(si.regs[TIMER + 8], 959999)
        self.assertEqual(si.regs[TIMER], 65)
        si.call("tick_pause", 0, 0xFFFFFFFE)
        si.call("tick_resume", 0, 0xFFFFFFFE)
        self.assertEqual(si.regs[TIMER + 4], 120 + cycles * 2)
        self.assertEqual(si.read(TICKS, "I"), (1,))
