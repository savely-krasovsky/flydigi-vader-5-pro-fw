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
