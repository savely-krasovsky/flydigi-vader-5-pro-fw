"""No ROM scheduler hooks. The CPU takes the timer interrupt and SWI 0."""

import unittest

from context import ELAPSED, JIFFIES, TIMER, Contexts
from kernel import QUEUE
from machine import ELF


class ContextTests(unittest.TestCase):
    def test_boot_tick(self):
        si = Contexts(elf=ELF)
        si.regs[TIMER + 4] = 1234
        si.call("tick_timer_init")
        self.assertEqual(si.regs[TIMER + 4], 0)
        self.assertEqual(si.regs[TIMER + 8], 959999)
        self.assertEqual(si.regs[TIMER], 65)

    def test_time_slice(self):
        si = Contexts(elf=ELF)
        si.prepare()
        _, first, second = si.tasks
        self.assertEqual(si.start(), second)
        self.assertEqual(si.regs[TIMER + 8], 959999)
        si.cpu.set_reg(0, 0x12345678)
        self.assertEqual(si.tick(), first)
        self.assertEqual(si.cpu.r[0], 0)
        self.assertEqual(si.tick(), second)
        self.assertEqual(si.cpu.r[0], 0x12345678)
        self.assertEqual(si.cpu.get_reg("irq_entries"), 4)
        self.assertEqual(si.read(ELAPSED, "I"), (2,))
        self.assertEqual(si.read(JIFFIES, "I"), (12,))

    def test_wait_while_lower_priority_task_runs(self):
        si = Contexts(elf=ELF)
        si.prepare((0, 1, 5))
        _, low, high = si.tasks
        self.assertEqual(si.start(), high)
        si.invoke("semaphore_create", None, QUEUE, 0)
        self.assertEqual(si.invoke("semaphore_wait", None, QUEUE, 2), low)
        self.assertEqual(si.tick(), low)
        self.assertEqual(si.tick(), high)
        self.assertEqual(si.cpu.r[0], 11)
        self.assertEqual(si.invoke("semaphore_wait", None, QUEUE, 0), low)
        self.assertEqual(si.invoke("semaphore_post", None, QUEUE), high)
        self.assertEqual(si.cpu.r[0], 0)
