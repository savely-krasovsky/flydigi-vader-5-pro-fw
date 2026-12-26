"""Schedule and cancel high-resolution timers in the standalone firmware."""

import unittest

from machine import ELF
from timers import HANDLER, HIGH, HIGH_TICKS, POOL, SEQUENCE, Timers, timers


class TimerTests(unittest.TestCase):
    def test_lifetime(self):
        si = Timers(elf=ELF)
        si.prepare()
        first = si.call("timer_high_poll", HANDLER)
        si.call("timer_high_once", 7, HANDLER, 5)
        si.call("timer_high_once", 8, HANDLER, 4)
        a, b, c = timers(si, HIGH)
        self.assertEqual((a, b), (POOL, POOL + 32))
        self.assertGreaterEqual(c, 0x200000)
        self.assertEqual(si.call("timer_high_idle"), 0)
        si.write(HIGH_TICKS, "I", 11)
        si.call("timer_high_dispatch")
        self.assertEqual(si.events, [(0, 0)])
        si.write(HIGH_TICKS, "I", 12)
        si.call("timer_high_dispatch")
        self.assertEqual(si.events, [(0, 0), (7, 0), (8, 0)])
        self.assertEqual(list(timers(si, HIGH)), [a])
        si.call("timer_high_cancel", first)
        self.assertEqual(si.call("timer_high_idle"), 0)
        si.call("timer_high_dispatch")
        self.assertEqual(si.call("timer_high_idle"), 1)

    def test_collision(self):
        si = Timers(elf=ELF)
        si.prepare()
        for i in range(3):
            si.write(SEQUENCE, "H", 65535)
            self.assertEqual(si.call("timer_high_poll", HANDLER), (HANDLER & 65535) + i)

    def test_post_to_owner(self):
        from context import JIFFIES
        from timers import MESSAGE, NAME, TaskTimers

        si = TaskTimers(elf=ELF)
        si.prepare()
        self.assertEqual(si.process(), 0)
        timer = si.call("timer_add", 1, HANDLER, 100)
        si.call("timer_modify", timer, 29)
        si.call("timer_set_argument", timer, 2)
        si.call("timer_once", 3, HANDLER, 5)
        self.assertEqual(si.process(), 2)
        si.write(JIFFIES, "I", 12)
        self.assertEqual(si.process(), 2)
        self.assertEqual(si.call("task_post", NAME, 0x400002, 0, 0), 0)
        self.assertEqual(si.call("task_wait", MESSAGE), 13)
        self.assertEqual(si.events, [3, 2])
        si.call("timer_cancel", timer)
        self.assertEqual(si.process(), 0)

    def test_timer1(self):
        from context import Contexts
        from timers import COUNTERS, LINE, PRESCALER, TIMER1, start_timer_clock

        si = Contexts(elf=ELF)
        start_timer_clock(si, 24000000)
        self.assertEqual(si.read(PRESCALER, "2I"), (1, 12000))
        self.assertEqual(si.regs[TIMER1], 0x19)
        self.assertEqual(si.regs[TIMER1 + 8], 12000)
        si.call("timer_high_once", 34, HANDLER, 25)
        si.write(COUNTERS, "I", 77)
        for _ in range(500):
            si.interrupt(LINE)
        self.assertEqual(si.read(COUNTERS, "3I"), (0, 100, 0))
        self.assertEqual(si.read(HIGH_TICKS, "I"), (510,))
        self.assertEqual(si.events, [34])
