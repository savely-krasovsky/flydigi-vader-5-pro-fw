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
