"""Queue and task invariants on the PI32v2 CPU, without the stock application."""

import unittest

from kernel import ITEMS, LIST, LOCK_DEPTH, QUEUE, STORAGE, members
from machine import ELF, Machine


class KernelTests(unittest.TestCase):
    def setUp(self):
        self.si = Machine(elf=ELF)

    def test_task_order(self):
        si = self.si
        si.call("list_init", LIST)
        for i, key in enumerate((4, 2, 4, 0xFFFFFFFF, 0, 0xFFFFFFFF)):
            node = ITEMS + 20 * i
            si.write(node, "I8xI", key, i)
            si.call("list_insert", LIST, node)
        self.assertEqual(list(members(si, LIST)), [4, 1, 0, 2, 3, 5])
        si.write(LIST + 4, "I", ITEMS)
        self.assertEqual(si.call("list_remove", ITEMS), 5)
        self.assertEqual(si.read(LIST + 4, "I"), (ITEMS + 20,))
        si.call("list_append", LIST, ITEMS)
        self.assertEqual(list(members(si, LIST)), [4, 0, 1, 2, 3, 5])
        self.assertEqual(si.read(LOCK_DEPTH, "I"), (0,))

    def test_static_queue(self):
        si = self.si
        self.assertEqual(si.call("queue_init", 3, 8, STORAGE, QUEUE, 0), QUEUE)
        self.assertEqual(si.read(QUEUE, "4I"), (STORAGE, STORAGE + 24, STORAGE, STORAGE + 16))
        self.assertEqual(si.read(QUEUE + 56, "3IbbB"), (0, 3, 8, -1, -1, 1))
        self.assertEqual(list(members(si, QUEUE + 16)), [])
        self.assertEqual(list(members(si, QUEUE + 36)), [])

    def test_counting_semaphore(self):
        si = self.si
        si.call("semaphore_create", QUEUE, 7)
        self.assertEqual(si.read(QUEUE, "4I"), (QUEUE,) * 4)
        self.assertEqual(si.read(QUEUE + 56, "3I"), (7, 255, 0))
        self.assertEqual(si.read(QUEUE + 76, "B"), (2,))


class SchedulerTests(unittest.TestCase):
    def test_round_robin(self):
        from kernel import SELECTED, seed_scheduler
        si = Machine(elf=ELF)
        _, low, high, peer = seed_scheduler(si, (0, 3, 7, 7))
        for task in (high, peer, high, peer):
            self.assertEqual(si.call("scheduler_select"), 1)
            self.assertEqual(si.read(SELECTED, "I"), (task,))
        si.write(STORAGE, "12s", b"thread1")
        self.assertEqual(si.call("task_find", STORAGE), low)

    def test_wrap(self):
        from kernel import MAX, READY, TICKS, WRAPS, seed_scheduler, switch
        si = Machine(elf=ELF)
        idle, task = seed_scheduler(si, now=MAX - 1)
        si.call("task_delay", 3)
        switch(si)
        self.assertEqual(si.call("task_current"), idle)
        self.assertEqual(si.call("scheduler_tick"), 0)
        self.assertEqual(si.call("scheduler_tick"), 0)
        self.assertEqual(si.read(WRAPS, "I"), (1,))
        self.assertEqual(si.call("scheduler_tick"), 1)
        self.assertEqual(si.read(TICKS, "I"), (1,))
        self.assertEqual(list(members(si, READY + 60)), [task])

    def test_deferred_wakeup(self):
        from kernel import MAX, PENDING_READY, SUSPENDED, empty, seed_scheduler, switch
        si = Machine(elf=ELF)
        idle, task = seed_scheduler(si)
        empty(si, LIST)
        si.call("scheduler_wait", LIST, MAX)
        si.call("scheduler_yield")
        switch(si)
        self.assertEqual(si.call("task_current"), idle)
        si.call("scheduler_suspend")
        self.assertEqual(si.call("scheduler_wake", LIST), 1)
        self.assertEqual(list(members(si, PENDING_READY)), [task])
        self.assertEqual(list(members(si, SUSPENDED)), [task])
        self.assertEqual(si.call("scheduler_resume"), 1)
        switch(si)
        self.assertEqual(si.call("task_current"), task)
        self.assertEqual(list(members(si, PENDING_READY)), [])
        self.assertEqual(list(members(si, SUSPENDED)), [])
        self.assertEqual(si.read(LOCK_DEPTH, "I"), (0,))
