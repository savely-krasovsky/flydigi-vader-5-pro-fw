"""Read and recover VM records using only the two source-built images."""

import unittest

from files import entry
from machine import ELF
from nor import PARTITION, VM_DATA
from storage import BUFFER
from vm import CURRENT, EMPTY, VM, Vm


class VmTests(unittest.TestCase):
    def setUp(self):
        self.si = Vm(elf=ELF)

    def start(self, *args, **kwargs):
        self.si.prepare(*args, **kwargs)
        self.assertEqual(self.si.call("vm_start", budget=500000), 0)

    def test_blank(self):
        self.start()
        self.assertEqual(self.si.read(VM_DATA, "I"), (CURRENT,))
        self.assertEqual(self.si.read(VM + 360, "IBB"), (PARTITION + 4, 80, 1))
        self.assertEqual(self.si.call("vm_read", 121, BUFFER, 32), (-252) & 0xFFFFFFFF)

    def test_last_wins(self):
        old = entry(21, b"xyz")
        self.start(CURRENT, EMPTY, old + entry(21, b"abcde"))
        self.assertEqual(self.si.read(VM + 24 + 21*2, "H"), (4 + len(old),))
        self.assertEqual(self.si.call("records_read", 21, BUFFER, 3), 3)
        self.assertEqual(self.si.load(BUFFER, 3), b"abc")

    def test_dirty_tail(self):
        latest = entry(121, b"abcde")
        self.start(CURRENT, EMPTY, entry(121, b"old") + latest + b"bad!")
        self.assertEqual(self.si.load(VM_DATA, 4096), b"\xff"*4096)
        self.assertEqual(self.si.read(VM_DATA + 4096, "I"), (CURRENT,))
        self.assertEqual(self.si.load(VM_DATA + 4100, len(latest)), latest)
        self.assertEqual(self.si.read(VM + 360, "IBB"), (PARTITION + 4100 + len(latest), 80, 3))
