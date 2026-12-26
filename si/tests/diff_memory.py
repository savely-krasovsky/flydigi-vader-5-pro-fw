"""Compare page ownership, table entries, failure results and MMU writes."""

import random

from diff_kernel import KernelPair
from machine import require
from memory import BASE, PAGE, POOL_WINDOWS, TABLE, Memory


class MemoryPair(KernelPair):
    def __init__(self, elf, app, windows=(), model=Memory):
        super().__init__(elf, app, (*POOL_WINDOWS, *windows), model)

    def check(self, name):
        super().check(name)
        require(self.factory.regs == self.rebuilt.regs, f"{name}: MMU registers")
        require(self.factory.writes == self.rebuilt.writes, f"{name}: MMU access order")
        for cpu in self.both:
            cpu.writes.clear()


def compare(elf, app):
    pair = MemoryPair(elf, app)
    for machine in pair.both:
        machine.cpu.poke(TABLE, bytes([0xFF]) * 3072)
        machine.start_mmu()
    pair.check("MMU setup")

    rng = random.Random(0xD86)
    for word in (0, *(1 << n for n in range(32)), 0xFFFFFFFF):
        pair.call("leading_zeros", 0x1E2EBCA, word, result=True)
    for length in (0, 1, 127, 128, 129, 4096, 8192):
        pair.call("mmu_map", 0xD86, BASE + 1, length, result=True)
        pair.call("mmu_unmap", 0xE86, BASE + 1, length)
        pair.call("mmu_unmap", 0xE86, BASE + 1, length)
    for _ in range(50):
        pages = rng.randrange(1, 35)
        src = BASE + PAGE * rng.randrange(50)
        dst = BASE + PAGE * rng.randrange(100, 150)
        pair.call("mmu_extend", 0x107C, src, pages * PAGE, result=True)
        pair.call("mmu_move", 0x1030, dst, src, pages * PAGE)
        pair.call("mmu_trim", 0xF8A, dst, pages * PAGE)
    pair.call("mmu_map", 0xD86, BASE, 941 * PAGE, result=True, budget=200000)
    pair.call("mmu_unmap", 0xE86, BASE, 941 * PAGE, budget=200000)
    pair.call("mmu_disable", 0x1E2E6C0)
    return pair.results()
