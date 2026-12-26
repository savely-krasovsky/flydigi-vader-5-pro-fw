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

    def test_startup_preserves_active_pages(self):
        si = self.si
        si.call("mmu_map", BASE, PAGE)
        mapped, = si.read(TABLE, "H")
        self.assertTrue(mapped & VALID)
        si.writes.clear()
        si.start_mmu()
        self.assertEqual(si.writes, [])
        self.assertEqual(si.read(TABLE, "H"), (mapped,))
        self.assertEqual(si.read(POOL + 216, "H"), (1,))

    def test_tag_updates_and_stack_prefix(self):
        si = self.si
        si.write(TABLE, "H", 0xC123)
        si.call("mmu_map", BASE, PAGE)
        self.assertEqual(si.read(TABLE, "H"), (0xC000 | VALID | 1534,))
        si.call("mmu_unmap", BASE, PAGE)
        self.assertEqual(si.read(TABLE, "H"), (0xC000 | 1534,))

        # An invalid tag stops the stack cursor even when more pages follow.
        si.call("mmu_extend", BASE + PAGE, PAGE)
        si.call("mmu_trim", BASE, 2 * PAGE)
        self.assertEqual(si.read(TABLE, "2H"), (0xC000 | 1534, VALID | 1534))
        si.call("mmu_trim", BASE + PAGE, PAGE)
        si.call("mmu_extend", BASE, PAGE)
        self.assertEqual(si.read(TABLE, "2H"), (VALID | 1534, 0))
        si.call("mmu_trim", BASE, PAGE)
        self.assertEqual(si.read(POOL + 216, "H"), (0,))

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

    def test_first_fit_across_bitmap_words(self):
        from memory import STACKS
        si = self.si
        # Leave a one-page gap and a four-page gap across the word boundary.
        bases = [si.call("stack_allocate", pages * PAGE) for pages in (1, 30, 4, 3)]
        for index in (0, 2):
            si.call("stack_release", bases[index])
        self.assertEqual(si.call("stack_allocate", 4 * PAGE), BASE + 31 * PAGE)
        self.assertEqual(si.call("stack_allocate", PAGE), BASE)
        self.assertEqual(si.read(STACKS, "2I"), (0, 0xFFFFFFC0))
        self.assertEqual(si.read(STACKS + 200, "B"), (4,))
        self.assertEqual(si.read(POOL + 216, "H"), (4,))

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


class HeapTests(unittest.TestCase):
    def test_zero_size_and_rounding(self):
        from memory import Stacks
        si = Stacks(elf=ELF)
        si.start_stacks()
        base = 0x20F000
        empty = si.call("malloc", 0)
        small = si.call("malloc", 4)
        self.assertEqual((empty, small), (base + 4, base + 12))
        self.assertEqual(si.read(small - 4, "I"), (0x5A5A000C,))
        self.assertEqual(si.call("malloc", 0x5A5A0000), 0)

    def test_coalescing_and_zero_fill(self):
        from memory import Stacks
        si = Stacks(elf=ELF)
        si.start_stacks()
        blocks = [si.call("malloc", size) for size in (44, 512, 122, 127)]
        si.store(blocks[1], b"\xFF" * 512)
        si.call("free", blocks[1])
        self.assertEqual(si.call("heap_zero", 512), blocks[1])
        self.assertEqual(si.load(blocks[1], 512), bytes(512))
        for index in (0, 2, 3, 1):
            si.call("free", blocks[index])
        self.assertEqual(si.read(0x4FC0, "I"), (0x20FF8,))
        self.assertEqual(si.read(POOL + 216, "H"), (2,))
        self.assertEqual(si.read(0x20F000, "II"), (0x20FF8, 0x22FFF8))
