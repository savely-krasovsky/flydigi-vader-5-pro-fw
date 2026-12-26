"""Controller task notification and its two-pass name checksum."""

import unittest
from binascii import crc_hqx

from machine import ELF
from storage import Storage

GROUP, WORKER, NAME, MESSAGE = 0x4D40, 0xE594, 0x18000, 0x18020
RUN = 0x1DFE010


class WorkerTests(unittest.TestCase):
    def test_registration(self):
        si = Storage(elf=ELF, seed=False)
        si.start_stacks()
        si.call("mailbox_init")
        si.call("task_launch", 0x1DF0000, si.symbols["controller_name"])
        si.write(GROUP, "II", GROUP, GROUP)
        name = b"hci_controller"
        si.store(NAME, name+b"\0")
        first = crc_hqx(name, 0)
        second = crc_hqx(b"\0"+name[:0:-1], 0)
        self.assertEqual(si.call("worker_name_id", NAME), first | second << 16)
        self.assertEqual(si.call("worker_register", WORKER, NAME, RUN, GROUP), 0)
        self.assertEqual(si.read(GROUP, "II"), (WORKER, WORKER))
        si.hook(RUN, lambda worker, *_: si.write(worker+21, "BB", 0, 5))
        si.call("worker_wake", WORKER)
        self.assertEqual(si.read(0xE574, "B"), (1,))
        self.assertEqual(si.call("task_wait", MESSAGE), 13)
        self.assertEqual(si.read(MESSAGE, "I"), (255,))
        si.call("workers_run", GROUP)
        self.assertEqual(si.read(0xE574, "B"), (0,))
        self.assertEqual(si.read(WORKER+21, "BB"), (0, 5))
        self.assertEqual(si.call("worker_remove", WORKER), 0)
        self.assertEqual(si.read(GROUP, "II"), (GROUP, GROUP))
