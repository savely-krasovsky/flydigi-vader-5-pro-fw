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


def compare_stacks(elf, app):
    from kernel import RUNNING, SCHEDULER_WINDOWS, SELECTED, TASKS
    from memory import STACKS, Stacks

    pair = MemoryPair(elf, app, ((STACKS, 204), (0x2D000, 0x3000), *SCHEDULER_WINDOWS), Stacks)
    for machine in pair.both:
        machine.start_stacks()
    pair.check("stack setup")

    # Fragment and reuse the pool. Include reservations spanning bitmap words.
    allocations = []
    for pages in (2, 4, 19, 15, 3, 11, 31, 7, 32, 17, 5, 53, 60, 8, 5):
        base = pair.call("stack_allocate", 0x1E2E54A, pages * PAGE, result=True)
        allocations.append(base)
    rng = random.Random(0x1E2E54A)
    rng.shuffle(allocations)
    while allocations:
        pair.call("stack_release", 0x1E2E636, allocations.pop())

    contexts = []
    for i, pages in enumerate((5, 12, 8, 8, 17)):
        base = pair.call("stack_allocate", 0x1E2E54A, pages * PAGE, result=True)
        top = base + pages * PAGE - 4
        sp = pair.call("stack_prepare", 0x1E2E6CC, top, 0x1E00100 + i * 2, result=True)
        task = TASKS + 92 * i
        for machine in pair.both:
            machine.write(task, "II", sp, pages * PAGE // 4)
            machine.write(task + 64, "I", base)
        pair.call("stack_base", 0x2748, task, result=True)
        contexts.append(task)
    for machine in pair.both:
        machine.write(RUNNING, "I", contexts[0])
    pair.call("stack_activate", 0x1E2E92A, contexts[0])
    for i in (0, 1, 2, 3, 4, 1, 0, 4, 3):
        for machine in pair.both:
            machine.write(SELECTED, "I", contexts[i])
            machine.cpu.set_reg("swi_pending", 1)
        selected = pair.call("stack_switch", 0x114A, result=True)
        require(selected == contexts[i], "Chosen task")
    return pair.results()
