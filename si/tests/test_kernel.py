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

    def test_scheduler_ram(self):
        for name in ("list_remove", "list_append", "update_deadline", "scheduler_tick",
                     "scheduler_select", "scheduler_resume", "task_find", "mailbox_find",
                     "enqueue", "scheduler_wake", "queue_send_irq", "mailbox_send",
                     "task_post_user", "task_current", "list_insert", "delay_current",
                     "task_delay", "dequeue", "timeout_start", "timeout_expired", "queue_empty",
                     "scheduler_wait", "queue_unlock", "queue_receive", "queue_count",
                     "queue_receive_irq", "queue_send", "semaphore_post", "mailbox_receive",
                     "application_wait", "interrupt_masked", "mutex_lock", "task_current_name",
                     "mutex_unlock", "list_init", "queue_init", "mutex_create", "task_create",
                     "task_spawn", "queue_destroy", "mass_lock_destroy", "semaphore_create",
                     "semaphore_wait", "task_release", "task_delete", "task_post", "task_flush",
                     "task_wait"):
            with self.subTest(name=name):
                address = self.si.symbols[name]
                self.assertGreaterEqual(address, self.si.symbols["__ram_code_start"])
                self.assertLess(address, self.si.symbols["__ram_code_end"])

    def test_static_queue(self):
        si = self.si
        self.assertEqual(si.call("queue_init", 3, 8, STORAGE, QUEUE, 0), QUEUE)
        self.assertEqual(si.read(QUEUE, "4I"), (STORAGE, STORAGE + 24, STORAGE, STORAGE + 16))
        self.assertEqual(si.read(QUEUE + 56, "3IbbB"), (0, 3, 8, -1, -1, 1))
        self.assertEqual(list(members(si, QUEUE + 16)), [])
        self.assertEqual(list(members(si, QUEUE + 36)), [])

    def test_mass_lock_destroy(self):
        from media import MASS_LOCK
        si = self.si
        si.call("mutex_create", MASS_LOCK)
        before = si.load(MASS_LOCK, 80)
        self.assertEqual((before[70], before[76]), (1, 1))
        si.call("mass_lock_destroy")
        self.assertEqual(si.load(MASS_LOCK, 80), before[:76] + b"\0" + before[77:])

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

    def test_forever_is_an_event_wait_only(self):
        from kernel import DEADLINE, DELAYS, MAX, SUSPENDED, seed_scheduler
        si = Machine(elf=ELF)
        for allow_forever, destination in ((False, DELAYS + 20), (True, SUSPENDED)):
            _, task = seed_scheduler(si, now=17)
            si.write(task + 89, "B", 1)
            si.call("scheduler_suspend")
            si.call("delay_current", MAX, int(allow_forever))
            self.assertEqual(si.read(task + 89, "B"), (0,))
            self.assertEqual(si.read(task + 20, "I"), (0 if allow_forever else 16,))
            self.assertEqual(list(members(si, destination)), [task])
            self.assertEqual(si.read(DEADLINE, "I"), (MAX,))
            self.assertEqual(si.read(LOCK_DEPTH, "I"), (1,))
            si.call("scheduler_resume")
            self.assertEqual(si.read(LOCK_DEPTH, "I"), (0,))

    def test_deferred_wakeup(self):
        from kernel import MAX, PENDING_READY, SUSPENDED, empty, seed_scheduler, switch
        si = Machine(elf=ELF)
        idle, task = seed_scheduler(si)
        empty(si, LIST)
        si.call("scheduler_wait", LIST, MAX)
        si.call("task_delay", 0)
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


class QueueTests(unittest.TestCase):
    def test_isr_does_not_consume(self):
        from kernel import seed_scheduler
        si = Machine(elf=ELF)
        seed_scheduler(si)
        si.call("semaphore_create", QUEUE, 1)
        si.cpu.set_reg("icfg", 0x208)
        self.assertEqual(si.call("semaphore_wait", QUEUE, 0), 3)
        self.assertEqual(si.call("queue_count", QUEUE), 1)
        for _ in range(260):
            si.call("semaphore_post", QUEUE)
        self.assertEqual(si.call("queue_count", QUEUE), 255)
        si.cpu.set_reg("icfg", 0x300)
        self.assertEqual(si.call("semaphore_wait", QUEUE, 0), 0)
        self.assertEqual(si.call("queue_count", QUEUE), 254)

    def test_fifo_wrap_and_peek(self):
        si = Machine(elf=ELF)
        si.call("queue_init", 2, 4, STORAGE, QUEUE, 0)
        src, dest = STORAGE + 32, STORAGE + 64
        si.write(src, "3I", 10, 11, 12)
        self.assertEqual(si.call("queue_send", QUEUE, src), 1)
        self.assertEqual(si.call("queue_send", QUEUE, src + 4), 1)
        self.assertEqual(si.call("queue_send", QUEUE, src + 8), 0)
        self.assertEqual(si.call("queue_receive", QUEUE, dest, 0, 1), 1)
        self.assertEqual(si.read(dest, "I"), (10,))
        self.assertEqual(si.call("queue_count", QUEUE), 2)
        self.assertEqual(si.call("queue_receive", QUEUE, dest, 0, 0), 1)
        self.assertEqual(si.call("queue_send", QUEUE, src + 8), 1)
        for expected in (11, 12):
            self.assertEqual(si.call("queue_receive", QUEUE, dest, 0, 0), 1)
            self.assertEqual(si.read(dest, "I"), (expected,))
        self.assertEqual(si.call("queue_receive", QUEUE, dest, 0, 0), 0)


class MutexTests(unittest.TestCase):
    def test_owner_and_nested_lock(self):
        from kernel import RUNNING, seed_scheduler
        si = Machine(elf=ELF)
        _, other, owner = seed_scheduler(si, (0, 2, 6))
        si.call("mutex_create", QUEUE)
        for depth in (1, 2, 3):
            self.assertEqual(si.call("mutex_lock", QUEUE, 0), 0)
            self.assertEqual(si.read(QUEUE + 12, "I"), (depth,))
            self.assertEqual(si.read(owner + 80, "I"), (1,))
        si.write(RUNNING, "I", other)
        si.call("mutex_unlock", QUEUE)
        self.assertEqual(si.read(QUEUE + 12, "I"), (3,))
        si.write(RUNNING, "I", owner)
        for depth in (2, 1, 0):
            si.call("mutex_unlock", QUEUE)
            self.assertEqual(si.read(QUEUE + 12, "I"), (depth,))
            self.assertEqual(si.read(owner + 80, "I"), (int(bool(depth)),))

    def test_priority_inheritance(self):
        from context import Contexts
        from kernel import READY
        si = Contexts(elf=ELF)
        si.prepare((0, 1, 7))
        _, owner, high = si.tasks
        self.assertEqual(si.start(), high)
        si.invoke("mutex_create", None, QUEUE)
        self.assertEqual(si.invoke("task_delay", None, 1), owner)
        si.invoke("mutex_lock", None, QUEUE, 0)
        self.assertEqual(si.tick(), high)
        self.assertEqual(si.invoke("mutex_lock", None, QUEUE, 0), owner)
        self.assertEqual(si.read(owner + 60, "I"), (7,))
        self.assertEqual(list(members(si, READY + 140)), [owner])
        self.assertEqual(list(members(si, QUEUE + 36)), [high])
        self.assertEqual(si.invoke("mutex_unlock", None, QUEUE), high)
        self.assertEqual(si.read(owner + 60, "I"), (1,))
        self.assertEqual(list(members(si, READY + 140)), [high])
        self.assertEqual(list(members(si, READY + 20)), [owner])
        self.assertEqual(si.read(QUEUE + 4, "I"), (high,))
