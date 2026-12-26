"""Read and recover VM records using only the two source-built images."""

import unittest

from files import entry
from machine import ELF
from nor import PARTITION, STATE, VM_DATA
from storage import BUFFER
from vm import BUSY, COPIED, COPYING, CURRENT, EMPTY, VM, Vm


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

    def test_recursive_access(self):
        self.start(CURRENT, EMPTY, entry(21, b"ready"))
        lock = VM + 280
        self.si.call("vm_enter")
        self.assertEqual(self.si.read(BUSY, "B"), (1,))
        self.assertEqual(self.si.read(lock + 12, "I"), (1,))

        # The busy flag is separate from the recursive mutex. The nested
        # read clears it, but the caller still holds the outer lock.
        self.assertEqual(self.si.call("vm_read", 21, BUFFER, 5), 5)
        self.assertEqual(self.si.read(BUSY, "B"), (0,))
        self.assertEqual(self.si.read(lock + 12, "I"), (1,))
        self.assertEqual(self.si.read(lock + 56, "I"), (0,))
        self.si.call("vm_leave")
        self.assertEqual(self.si.read(lock + 12, "I"), (0,))
        self.assertEqual(self.si.read(lock + 56, "I"), (1,))

    def test_last_wins(self):
        old = entry(21, b"xyz")
        self.start(CURRENT, EMPTY, old + entry(21, b"abcde"))
        self.assertEqual(self.si.read(VM + 24 + 21*2, "H"), (4 + len(old),))
        self.assertEqual(self.si.call("records_read", 21, BUFFER, 3), 3)
        self.assertEqual(self.si.load(BUFFER, 3), b"abc")

    def test_prefix_validates_the_entire_record(self):
        body = bytes(range(256)) + bytes(range(35))
        self.start(CURRENT, EMPTY, entry(121, body))
        # The index has already selected the record. Changing the stored
        # key nibble must not change the 12-bit length.
        self.si.write(VM_DATA + 6, "B", (len(body) & 15) << 4 | 15)
        self.assertEqual(self.si.call("vm_read", 121, BUFFER, 65535, budget=50000), len(body))
        self.assertEqual(self.si.load(BUFFER, len(body)), body)
        self.si.store(VM_DATA + 8 + len(body) - 1, b"!")
        self.si.store(BUFFER, b"abc")
        self.assertEqual(self.si.call("vm_read", 121, BUFFER, 3, budget=50000), (-252) & 0xFFFFFFFF)
        self.assertEqual(self.si.load(BUFFER, 3), b"abc")

    def test_dirty_tail(self):
        latest = entry(121, b"abcde")
        self.start(CURRENT, EMPTY, entry(121, b"old") + latest + b"bad!")
        self.assertEqual(self.si.load(VM_DATA, 4096), b"\xff"*4096)
        self.assertEqual(self.si.read(VM_DATA + 4096, "I"), (CURRENT,))
        self.assertEqual(self.si.load(VM_DATA + 4100, len(latest)), latest)
        self.assertEqual(self.si.read(VM + 360, "IBB"), (PARTITION + 4100 + len(latest), 80, 3))

    def test_collect_live_records_in_key_order(self):
        first = entry(21, bytes(range(256)) + b"!")
        second = entry(121, b"model")
        self.start(CURRENT, EMPTY, second + entry(21, b"old") + first)
        self.si.call("vm_collect", budget=500000)
        self.assertEqual(self.si.load(VM_DATA, 4096), b"\xff"*4096)
        self.assertEqual(self.si.load(VM_DATA + 4100, len(first+second)), first+second)
        marks = [int.from_bytes(event[2], "little") for event in self.si.events
                 if event[:2] == ("program", PARTITION + 4096)]
        self.assertEqual(marks, [COPYING, COPIED, CURRENT])
        self.assertEqual(self.si.read(VM + 24 + 21*2, "H"), (4,))
        self.assertEqual(self.si.read(VM + 24 + 121*2, "H"), (4 + len(first),))

    def test_collect_pending_spare_and_bad_length(self):
        self.start(CURRENT, EMPTY, entry(21, b"old"))
        self.si.write(VM + 20, "H", 1)
        before = self.si.load(VM, 368)
        self.si.call("vm_collect")
        self.assertEqual(self.si.events, [])
        self.assertEqual(self.si.load(VM, 368), before)
        # The indexed record now claims 4095 bytes. Neither bank can
        # hold that record plus its header, so collection formats both.
        self.si.write(VM + 20, "H", 0)
        self.si.write(VM_DATA + 6, "H", 0xFFF0)
        self.si.call("vm_collect", budget=500000)
        self.assertEqual(self.si.read(VM_DATA, "I"), (CURRENT,))
        self.assertEqual(self.si.load(VM_DATA + 4, 8188), b"\xff"*8188)
        self.assertEqual(self.si.load(VM + 24, 256), bytes(256))
        self.assertEqual(self.si.read(VM + 360, "I"), (PARTITION + 4,))

    def test_identical_prefix(self):
        self.si.start_stacks()
        self.start()
        self.si.store(BUFFER, b"abcdef")
        self.assertEqual(self.si.call("vm_write", 121, BUFFER, 6, budget=50000), 6)
        next_write = self.si.read(VM + 360, "I")
        self.assertEqual(self.si.call("vm_write", 121, BUFFER, 3, budget=50000), 3)
        self.assertEqual(self.si.events, [])
        self.assertEqual(self.si.read(VM + 360, "I"), next_write)
        self.assertEqual(self.si.call("records_read", 121, BUFFER, 6), 6)
        self.assertEqual(self.si.load(BUFFER, 6), b"abcdef")

    def test_dma_body_only(self):
        self.si.start_stacks()
        self.start()
        self.si.store(BUFFER, bytes(512))
        self.assertEqual(self.si.call("vm_write_dma", 125, BUFFER, 512, budget=50000), 512)
        self.assertEqual([op for op, *_ in self.si.events],
                         ["program", "program DMA", "program DMA", "program DMA"])
        self.assertEqual(self.si.load(VM_DATA + 4, 516), entry(125, bytes(512)))

    def test_dma_body_rejected_after_header(self):
        self.si.start_stacks()
        self.start()
        self.si.write(STATE + 4, "I", PARTITION + 8)
        self.si.store(BUFFER, b"abc")
        self.assertEqual(self.si.call("vm_write_dma", 121, BUFFER, 3, budget=50000), 3)
        self.assertEqual(self.si.events, [("program", PARTITION + 4, entry(121, b"abc")[:4])])
        self.assertEqual(self.si.read(VM + 24 + 121*2, "H"), (4,))
        self.assertEqual(self.si.read(VM + 360, "I"), (PARTITION + 11,))
        self.assertEqual(self.si.call("vm_read", 121, BUFFER, 3), (-252) & 0xFFFFFFFF)
