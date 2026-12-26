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
