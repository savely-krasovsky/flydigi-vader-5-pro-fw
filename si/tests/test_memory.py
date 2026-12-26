"""Run the physical page allocator with no reference image."""

import unittest

from machine import ELF
from memory import BASE, MMU, PAGE, POOL, TABLE, VALID, Memory


class PageTests(unittest.TestCase):
    def setUp(self):
        self.si = Memory(elf=ELF)
        self.si.start_mmu()

    def test_pool_excludes_vectors_and_table(self):
        si = self.si
        self.assertEqual(si.read(POOL + 200, "3I4H"),
                         (0x11C00, 0x2FF80, 0x1D680, 568, 1535, 0, 941))
        bits = int.from_bytes(si.cpu.peek(POOL, 192), "little")
        available = {i for i in range(1536) if bits >> i & 1}
        self.assertEqual(available, set(range(568, 1406)) | set(range(1432, 1535)))
        self.assertEqual(si.regs[MMU], 1)
        self.assertEqual(si.cpu.peek(TABLE, 3072), bytes(3072))

    def test_lowest_group_and_reuse(self):
        si = self.si
        self.assertEqual(si.call("mmu_map", BASE, 0), 0xFFFFFFFF)
        si.call("mmu_map", BASE, 941 * PAGE, budget=200000)
        self.assertEqual(si.read(POOL + 216, "H"), (941,))
        self.assertEqual(si.read(TABLE, "H"), (VALID | 1534,))
        self.assertEqual(si.read(TABLE + 940 * 2, "H"), (VALID | 568,))
        si.call("mmu_unmap", BASE, 941 * PAGE, budget=200000)
        self.assertEqual(si.read(POOL + 216, "H"), (0,))
        self.assertEqual(si.read(TABLE, "H"), (1534,))
        si.call("mmu_extend", BASE + PAGE, PAGE + 1)
        self.assertEqual(si.read(TABLE + 2, "2H"), (VALID | 1534, VALID | 1533))
        si.call("mmu_move", BASE, BASE + PAGE, PAGE)
        self.assertEqual(si.read(TABLE, "2H"), (VALID | 1534, 0))
        si.call("mmu_trim", BASE, PAGE)
        self.assertEqual(si.read(TABLE, "H"), (0,))
        self.assertEqual(si.read(POOL + 216, "H"), (1,))


class StackTests(unittest.TestCase):
    def setUp(self):
        from memory import Stacks
        self.si = Stacks(elf=ELF)
        self.si.start_stacks()

    def test_top_page_and_entry(self):
        si = self.si
        base = si.call("stack_allocate", 8 * PAGE)
        self.assertEqual(base, BASE)
        self.assertEqual(si.read(POOL + 216, "H"), (1,))
        self.assertEqual(si.cpu.peek(TABLE, 14), bytes(14))
        entry = 0x1E00122
        top = base + 8 * PAGE
        pointer = si.call("stack_prepare", top - 4, entry)
        self.assertEqual(pointer, top - 76)
        frame = si.read(si.physical(pointer), "19I")
        self.assertEqual(frame[:4], (entry, 0x5555AAA3, 0, 0))
        self.assertEqual(frame[4:], tuple(int(f"{i:02}" * 4, 16) for i in range(1, 16)))
        si.call("stack_release", base)
        self.assertEqual(si.read(POOL + 216, "H"), (0,))

    def test_spare_pages_follow_running_task(self):
        from kernel import RUNNING, SELECTED, TASKS
        si = self.si
        for i, pages in enumerate((6, 10)):
            base = si.call("stack_allocate", pages * PAGE)
            pointer = si.call("stack_prepare", base + pages * PAGE - 4, 0x1E00200)
            task = TASKS + 92 * i
            si.write(task, "I", pointer)
            si.write(task + 64, "I", base)
        si.call("stack_activate", TASKS)
        spare = si.physical(BASE + PAGE)
        self.assertEqual(si.read(spare, "I"), (0x5A5A5A5A,))
        si.write(RUNNING, "I", TASKS)
        si.write(SELECTED, "I", TASKS + 92)
        si.call("stack_switch")
        self.assertEqual(si.read(RUNNING, "I"), (TASKS + 92,))
        self.assertEqual(si.physical(BASE + 7 * PAGE), spare)
        self.assertEqual(si.read(POOL + 216, "H"), (10,))
        self.assertEqual(si.cpu.peek(TABLE, 10), bytes(10))
