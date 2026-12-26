"""Schedule and cancel high-resolution timers in the standalone firmware."""

import unittest

from machine import ELF
from timers import HANDLER, HIGH, HIGH_TICKS, NORMAL, POOL, SEQUENCE, USER, Timers, timers


class TimerTests(unittest.TestCase):
    def test_timer_lists_and_sleep_vote(self):
        si = Timers(elf=ELF)
        self.assertEqual(si.symbols["static_hi_timer_begin"], 0x4F74)
        self.assertEqual(si.symbols["static_hi_timer_end"], 0x4F74)
        for head in (HIGH, NORMAL, USER):
            self.assertEqual(si.read(head, "2I"), (head, head))
        si.prepare()
        si.call("timer_user_start")
        user, = timers(si, USER)
        self.assertEqual(si.call("timer_high_idle"), 1)
        poll = si.call("timer_high_poll", HANDLER)
        self.assertEqual(si.call("timer_high_idle"), 0)
        si.call("timer_high_cancel", poll)
        si.call("timer_high_dispatch")
        self.assertEqual(si.call("timer_high_idle"), 1)
        self.assertEqual(list(timers(si, USER)), [user])
        si.call("timer_user_cancel", si.read(user + 28, "H")[0])
        si.call("timer_high_dispatch")
        self.assertEqual(list(timers(si, USER)), [])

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

    def test_timer1_divisor_limits(self):
        from context import Contexts, RATE
        from timers import PRESCALER, TIMER1, start_timer_clock

        si = Contexts(elf=ELF)
        start_timer_clock(si, 65534000)
        self.assertEqual(si.read(PRESCALER, "2I"), (2, 8191))
        for rate, index, period in ((128000, 16, 0), (129000, 0, 258),
                                    (65533999, 1, 32766), (65534000, 2, 8191),
                                    (65536000, 2, 8192), (262136000, 3, 8191)):
            with self.subTest(rate=rate):
                si.call("timer_clock_stop")
                self.assertEqual(si.regs[TIMER1], 0)
                si.write(RATE + 8, "I", rate)
                si.call("timer_clock_restart")
                self.assertEqual(si.read(PRESCALER, "2I"), (index, period))
                self.assertEqual(si.regs[TIMER1], (index << 4) | 9)
                self.assertEqual(si.regs[TIMER1 + 8], period)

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
