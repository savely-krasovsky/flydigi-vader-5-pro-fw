"""Task registry, stack reservations and embedded mailbox storage."""

import unittest

from kernel import RUNNING, SCHEDULER
from machine import ELF
from memory import STACKS, Stacks

NAME = 0x7200


class TaskTests(unittest.TestCase):
    def setUp(self):
        self.si = Stacks(elf=ELF)
        self.si.start_stacks()
        self.si.call("mailbox_init")

    def launch(self, name):
        si = self.si
        si.write(NAME, "12s", name)
        si.call("task_launch", 0x1DF0000, NAME)
        task = si.call("task_find", NAME)
        self.assertTrue(task)
        return task

    def test_config(self):
        si = self.si
        bt = self.launch(b"btmainstack")
        self.assertEqual(si.read(bt + 4, "I"), (1280,))
        self.assertEqual(si.read(bt + 60, "I"), (5,))
        self.assertEqual(si.call("task_current_name"), si.symbols["bt_main_name"])
        queue = si.call("mailbox_find", bt)
        self.assertEqual(si.read(queue + 60, "II"), (192, 4))
        self.assertEqual(si.read(queue + 76, "B"), (5,))
        timer = self.launch(b"systimer")
        self.assertEqual(si.read(RUNNING, "I"), (timer,))
        self.assertEqual(si.call("mailbox_find", timer), 0)

    def test_delete_and_reuse(self):
        si = self.si
        self.launch(b"sys_event")
        old = self.launch(b"app_core")
        self.assertEqual(si.read(STACKS + 200, "B"), (2,))
        si.call("task_delete", NAME)
        self.assertEqual(si.call("task_find", NAME), 0)
        self.assertEqual(si.read(SCHEDULER, "I"), (1,))
        self.assertEqual(si.read(STACKS + 200, "B"), (1,))
        self.assertEqual(self.launch(b"app_core"), old)

    def test_mailbox_header(self):
        si = self.si
        task = self.launch(b"app_core")
        queue = si.call("mailbox_find", task)
        storage, = si.read(queue, "I")
        args, message = NAME + 32, NAME + 64
        si.write(args, "3I", 17, 31, 47)
        self.assertEqual(si.call("task_post", NAME, 0xAB1234, 3, args), 0)
        self.assertEqual(si.read(storage, "4I"), (0xAB123403, 17, 31, 47))
        self.assertEqual(si.call("task_wait", message), 13)
        self.assertEqual(si.read(message, "4I"), (0xAB1234, 17, 31, 47))

    def test_opaque_message_words(self):
        si = self.si
        self.launch(b"app_core")
        # task_post counts words while copying an arbitrary byte buffer.
        args, message = NAME + 33, NAME + 64
        payload = bytes((0x80, 1, 0xFF, 0, 2, 3, 4, 5))
        si.store(args, payload)
        self.assertEqual(si.call("task_post", NAME, 0x400001, 2, args), 0)
        si.store(args, bytes(8))
        self.assertEqual(si.call("task_wait", message), 13)
        self.assertEqual(si.load(message + 4, 8), payload)

    def test_cancel_keeps_fifo_order(self):
        si = self.si
        self.launch(b"app_core")
        args = NAME + 32
        message = NAME + 64
        for index, kind in enumerate((0x400004, 0x400007, 0x400004, 0x400008)):
            si.write(args, "I", index)
            self.assertEqual(si.call("task_post", NAME, kind, 1, args), 0)
        self.assertEqual(si.call("task_cancel", NAME, 0x400004), 0)
        for kind, index in ((0x400007, 1), (0x400008, 3)):
            self.assertEqual(si.call("task_wait", message), 13)
            self.assertEqual(si.read(message, "II"), (kind, index))
        self.assertEqual(si.call("task_cancel", NAME, 0x400004), 23)
