"""Compare page ownership, table entries, failure results and MMU writes."""

import itertools
import random

from diff_kernel import KernelPair
from kernel import LOCK_DEPTH
from machine import OK, RETURN, VECTORS, require
from memory import BASE, MMU, PAGE, POOL_WINDOWS, TABLE, VALID, Memory


class MemoryPair(KernelPair):
    def __init__(self, elf, app, windows=(), model=Memory):
        super().__init__(elf, app, (*POOL_WINDOWS, *windows), model)

    def check(self, name):
        super().check(name)
        require(self.factory.regs == self.rebuilt.regs, f"{name}: MMU registers")
        require(self.factory.writes == self.rebuilt.writes, f"{name}: MMU access order")
        if name == "mmu_move":
            require(self.factory.writes == [(MMU, 0x11), (MMU, 1)], "MMU tag write gate")
        for cpu in self.both:
            cpu.writes.clear()


def interrupt_move(machine, destination, nested):
    """Request a timer IRQ while the first of two tags exists in both slots."""
    core = machine.cpu
    line = 35
    machine.write(VECTORS + 4 * line, "I", machine.symbols.get("sleep_system_irq", 0x1E0D992))
    core.irq_setup(VECTORS, 60)
    core.irq_config(line, True, 3)
    core.set_reg("icfg", 0x300)
    if nested:
        lock = machine.symbols.get("interrupt_lock", 0xD5E)
        machine.call(lock)
        machine.call(lock)
    core.set_reg("sp", machine.call_stack)
    # Keep the interrupt stack clear of the active mmu_move frame.
    core.set_reg("ssp", machine.call_stack - 128)
    core.set_reg("rets", RETURN)
    start = machine.symbols.get("mmu_move", 0x1030)
    core.pc = start
    for reg, value in enumerate((destination, BASE, 2 * PAGE)):
        core.set_reg(reg, value)

    target = TABLE + 2 * ((destination - BASE) // PAGE)
    tags = machine.load(TABLE, 4)
    require(machine.load(target, 4) == bytes(4), "MMU destination already mapped")
    for _ in range(80):
        require(machine.run(1) == 1 and core.status == OK, "MMU publication")
        if machine.load(target, 2) == tags[:2]:
            break
    require(machine.load(target, 2) == tags[:2] and machine.load(TABLE, 4) == tags,
            "No transient duplicate mapping")
    entries = core.get_reg("irq_entries")
    core.irq_line(line, 1)
    if nested:
        # With both locks held the IRQ stays pending across the entire
        # move and the inner unlock. Step the outer return through STI.
        machine.resume(start, 5000)
        start = machine.symbols.get("interrupt_unlock", 0xD70)
        machine.call(start)
        require(core.get_reg("irq_entries") == entries and machine.read(LOCK_DEPTH, "I") == (1,),
                "IRQ escaped the outer lock")
        core.pc = start
        # The outer unlock only needs the depth and its address. A pending
        # interrupt must see the caller's next argument untouched.
        core.set_reg(2, 0xABCD1234)
    for _ in range(30):
        require(machine.run(1) == 1 and core.status == OK, "MMU IRQ dispatch")
        if core.get_reg("irq_entries") != entries:
            break
    core.irq_line(line, 0)
    require(core.get_reg("irq_entries") == entries + 1 and machine.read(LOCK_DEPTH, "I") == (0,),
            "Pending timer IRQ was not released at depth zero")
    if nested:
        # The first timer instruction pushes RETI, RETS and PSR. The saved
        # return PC is visible in the app_core record buffer on empty flash.
        saved_pc, caller, status = machine.read(core.get_reg("sp"), "3I")
        require(saved_pc == core.get_reg("reti") == start + 18,
                "The pending IRQ must return to the RTS following STI")
        # The final decrement sets both zero and carry.
        require(caller == RETURN and status == 6 and core.get_reg("usp") == machine.call_stack,
                "IRQ saved the outer unlock caller and subtraction flags")
        require(core.get_reg(0) == LOCK_DEPTH and core.get_reg(1) == 0
                and core.get_reg(2) == 0xABCD1234, "Unlock register contract")
    require(machine.regs[MMU] == (1 if nested else 0x11), "MMU gate at IRQ entry")
    require(machine.load(TABLE, 4) == bytes(4) and machine.load(target, 4) == tags,
            "IRQ observed a partially moved batch")
    machine.resume(start, 5000)
    require(core.get_reg("icfg") == 0x300, "MMU IRQ return")


def empty_before_startup(elf, app):
    # Exercise the public API on an empty physical range. Normal kernel
    # startup installs the virtual window before any real page allocation.
    class ColdMemory(Memory):
        ordered_windows = ((0, PAGE), (TABLE, 3072))

    pair = KernelPair(elf, app, POOL_WINDOWS, ColdMemory)
    for cpu in pair.both:
        cpu.store(TABLE, b"\xff"*3072)
    windows = (*POOL_WINDOWS, (0, PAGE))
    snapshots = [tuple(cpu.load(a, n) for a, n in windows) for cpu in pair.both]
    for name, entry in (("mmu_map", 0xD86), ("mmu_extend", 0x107C), ("mmu_unmap", 0xE86),
                        ("mmu_trim", 0xF8A), ("mmu_move", 0x1030)):
        args = (0, 0, 0) if name == "mmu_move" else (0, 0)
        mapping = name in ("mmu_map", "mmu_extend")
        result = pair.call(name, entry, *args, result=mapping)
        if mapping:
            require(result == 0xffffffff, "Zero-length mapping returns MAP_FAILED")
        # Only the stack helpers open the table write gate unconditionally.
        writes = [(MMU, 16), (MMU, 0)] if name in ("mmu_trim", "mmu_move") else []
        for cpu, before in zip(pair.both, snapshots, strict=True):
            require(cpu.regs[MMU] == 0 and cpu.writes == writes, "Keep MMU disabled")
            cpu.writes.clear()
            require(tuple(cpu.load(a, n) for a, n in windows) == before,
                    "Empty range leaves the page pool and tags untouched")
            if cpu.ram_order is not None:
                require(cpu.ram_order.reads == cpu.ram_order.writes == 0, "No page tag accesses")
    for cpu in pair.both:
        cpu.start_mmu()
    pair.check("MMU startup after empty ranges")
    require(pair.call("mmu_map", 0xD86, BASE, PAGE, result=True) == BASE, "Map first virtual page")
    require(pair.factory.read(TABLE, "H")[0] & VALID, "First virtual tag")
    pair.call("mmu_unmap", 0xE86, BASE, PAGE)
    require(not (pair.factory.read(TABLE, "H")[0] & VALID), "Release first virtual page")
    return pair.results()


def compare(elf, app):
    pair = MemoryPair(elf, app)
    for machine in pair.both:
        machine.cpu.poke(TABLE, bytes([0xFF]) * 3072)
        machine.start_mmu()
    pair.check("MMU setup")
    pair.call("mmu_map", 0xD86, BASE, PAGE, result=True)
    for machine in pair.both:
        machine.start_mmu()
        require(not machine.writes, "Second startup reset the page table")
        require(machine.read(TABLE, "H")[0] & VALID, "Second startup discarded a mapping")
    pair.check("MMU already initialized")
    pair.call("mmu_unmap", 0xE86, BASE, PAGE)

    rng = random.Random(0xD86)
    for word in (0, *(1 << n for n in range(32)), 0xFFFFFFFF):
        pair.call("leading_zeros", 0x1E2EBCA, word, result=True)
    for length in (0, 1, 127, 128, 129, 4096, 8192):
        pair.call("mmu_map", 0xD86, BASE + 1, length, result=True)
        pair.call("mmu_unmap", 0xE86, BASE + 1, length)
        pair.call("mmu_unmap", 0xE86, BASE + 1, length)
    # Heap operations preserve the two reserved bits, while a stack
    # extension installs an entirely new tag.
    for machine in pair.both:
        machine.write(TABLE, "2H", 0xC123, 0x8004)
    pair.call("mmu_map", 0xD86, BASE, 2 * PAGE, result=True)
    pair.call("mmu_unmap", 0xE86, BASE, 2 * PAGE)
    pair.call("mmu_extend", 0x107C, BASE + PAGE, PAGE, result=True)
    pair.call("mmu_trim", 0xF8A, BASE, 2 * PAGE)
    pair.call("mmu_trim", 0xF8A, BASE + PAGE, PAGE)

    for _ in range(50):
        pages = rng.randrange(1, 35)
        src = BASE + PAGE * rng.randrange(50)
        dst = BASE + PAGE * rng.randrange(100, 150)
        pair.call("mmu_extend", 0x107C, src, pages * PAGE, result=True)
        pair.call("mmu_move", 0x1030, dst, src, pages * PAGE)
        pair.call("mmu_trim", 0xF8A, dst, pages * PAGE)
    # REP skips a zero count and processes up to 32 tags per batch.
    # Only the byte count rounds up. Both cursors start at the page
    # containing the given address, even for an unaligned argument.
    dest = BASE + 512 * PAGE
    lengths = (0, 1, 31 * PAGE, 32 * PAGE, 32 * PAGE + 1, 257 * PAGE)
    for flags, size in itertools.product((0x100, 0x200, 0x300), lengths):
        pages = (size + PAGE - 1) // PAGE
        pair.call("mmu_extend", 0x107C, BASE, size, result=True, budget=30000)
        for machine in pair.both:
            machine.cpu.set_reg("icfg", flags)
            if pages:
                tag = machine.read(TABLE, "H")[0]
                machine.write(TABLE, "H", tag | 0xC000)
        tags = pair.factory.load(TABLE, 2 * pages) if pages else b""
        pair.call("mmu_move", 0x1030, dest + PAGE - 1, BASE + 1, size, budget=30000)
        require(pair.factory.cpu.get_reg("icfg") == flags, "MMU move changed IRQ mask")
        if pages:
            require(pair.factory.load(TABLE, 2 * pages) == bytes(2 * pages)
                    and pair.factory.load(TABLE + 2 * 512, 2 * pages) == tags,
                    "MMU transfer including reserved bits")
        pair.call("mmu_trim", 0xF8A, dest, size, budget=30000)
    for nested in (False, True):
        pair.call("mmu_extend", 0x107C, BASE, 2 * PAGE, result=True)
        for machine in pair.both:
            interrupt_move(machine, dest, nested)
        pair.check("mmu_move")
        pair.call("mmu_trim", 0xF8A, dest, 2 * PAGE)
    pair.call("mmu_map", 0xD86, BASE, 941 * PAGE, result=True, budget=200000)
    pair.call("mmu_unmap", 0xE86, BASE, 941 * PAGE, budget=200000)
    pair.call("mmu_disable", 0x1E2E6C0)
    counts, covered = pair.results()
    calls, reached = empty_before_startup(elf, app)
    return counts + calls, covered | reached


def switch_with_faults(machine, outgoing, incoming):
    """Let each fault return and arrange a new one for the following check."""
    from kernel import RUNNING, SELECTED

    old, = machine.read(outgoing, "I")
    new, = machine.read(incoming, "I")
    guard = machine.read(outgoing + 64, "I")[0] + PAGE
    next_guard = machine.read(incoming + 64, "I")[0] + PAGE
    machine.write(SELECTED, "I", incoming)
    machine.cpu.set_reg("swi_pending", 1)
    machine.write(outgoing, "I", guard - 4)

    def fault(*_):
        require(machine.read(RUNNING, "I") == (outgoing,), "Outgoing task until guard checks pass")
        require(machine.cpu.get_reg("swi_pending") == 1, "SWI pending during stack checks")
        if not machine.events:
            machine.write(outgoing, "I", old)
            machine.write(incoming, "I", next_guard - 4)
        elif len(machine.events) == 1:
            machine.write(incoming, "I", new)
            machine.write(guard, "I", 0)
        machine.events.append("fault")

    machine.hook(machine.symbols.get("stack_fault", 0x1E29A16), fault)


def compare_stacks(elf, app):
    from kernel import RUNNING, SCHEDULER_WINDOWS, SELECTED, TASKS
    from memory import STACKS, SWI_CLEAR, Stacks

    class Switch(Stacks):
        def mmio(self, address, width, write, value):
            if address == SWI_CLEAR:
                self.events.append(("publish", self.read(RUNNING, "I")[0]))
            return super().mmio(address, width, write, value)

    pair = MemoryPair(elf, app, ((STACKS, 204), (0x2D000, 0x3000), *SCHEDULER_WINDOWS), Switch)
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

    # The final slot in the bitmap must survive truncation to a 16-bit byte offset.
    for pages in (479, 1):
        base = pair.call("stack_allocate", 0x1E2E54A, pages * PAGE, result=True, budget=23000)
        allocations.append(base)
    require(allocations[-1] == BASE + 479 * PAGE, "Last virtual stack page")
    while allocations:
        pair.call("stack_release", 0x1E2E636, allocations.pop(), budget=23000)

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
        for machine in pair.both:
            require(machine.events == [("publish", selected)], "Publish before SWI clear")

    # Check expansion, trimming and equal-size transfers after both stack
    # pointers were repaired by a returning reset hook.
    for source, target in ((3, 1), (1, 2), (2, 3)):
        incoming = contexts[target]
        for machine in pair.both:
            switch_with_faults(machine, contexts[source], incoming)
        selected = pair.call("stack_switch", 0x114A, result=True)
        require(selected == incoming, "Chosen task after stack faults")
        for machine in pair.both:
            require(machine.events == ["fault"] * 3 + [("publish", incoming)],
                    "Check both pointers, then the old guard, then publish")
            guard = machine.read(incoming + 64, "I")[0] + PAGE
            require(machine.read(guard, "I") == (0x5A5A5A5A,), "Restore incoming stack guard")
    return pair.results()


def compare_heap(elf, app):
    from memory import Stacks

    # Include the physical pages touched by these traces. The test call stack
    # resides below the pool. The MMU windows include unmapped pages as well.
    pair = MemoryPair(elf, app, ((0x4FB8, 12), (0x117A8, 8),
                                 (0x20000, 0xBF00), (0x2CC00, 0x3380)), Stacks)
    for machine in pair.both:
        machine.start_stacks()
    rng = random.Random(0x1E2E342)
    blocks = []
    for length in (0, 1, 4, 8, 16, 120, 124, 127, 128, 129, 255, 4096, 0x5A5A0000, 0xFFFFFFFF):
        address = pair.call("heap_allocate", 0x1E2E342, length, result=True, budget=30000)
        if length == 0:
            require(address == BASE + 480 * PAGE + 4, "First zero-length allocation")
            require(pair.factory.read(address - 4, "I") == (0x5A5A0008,), "Minimum heap block")
        pair.call("heap_release", 0x1E2E22A, address, budget=30000)
    # Bit 17 belongs to the allocation marker. A request with only that
    # bit set fits the virtual arena but must fail before mapping a page.
    end, minimum, available = pair.factory.read(0x4FB8, "III")
    require(available > 0x20000 and minimum == available - 4104, "Heap low watermark")
    address = pair.call("heap_allocate", 0x1E2E342, 0x20000, result=True)
    require(not address and pair.factory.read(0x4FB8, "III") == (end, minimum, available),
            "Marked request changed the heap")
    # A first-fit hole can keep an eight-byte free node, but a four-byte
    # residue has no room for a link and stays with the allocated block.
    for length, used in ((32, 40), (36, 48), (40, 48)):
        left, hole, right = [pair.call("malloc", 0x1E2E53E, size, result=True)
                             for size in (8, 40, 8)]
        pair.call("free", 0x1E2E340, hole)
        replacement = pair.call("heap_allocate", 0x1E2E342, length, result=True)
        require(replacement == hole, "Reuse first fitting hole")
        require(pair.factory.read(hole-4, "I") == (0x5A5A0000 | used,), "Split threshold")
        small = pair.call("heap_allocate", 0x1E2E342, 0, result=True)
        require(small == (hole+40 if used == 40 else right+16), "Reusable free header")
        for address in (replacement, right, small, left):
            pair.call("heap_release", 0x1E2E22A, address)
        require(pair.factory.read(0x4FC0, "I") == (available,), "First-fit coalescing")
    # Leave 8, 4 or 0 bytes at the end of the first page. A split header
    # needs two words. Free its neighbours in both orders across the seam.
    for first in (112, 116, 120):
        for order in itertools.permutations(range(3)):
            addresses = [pair.call("malloc", 0x1E2E53E, length, result=True)
                         for length in (first, 120, 129)]
            require(addresses[1] - addresses[0] == (120 if first == 112 else 128),
                    "Split across MMU pages")
            for index in order:
                pair.call("free", 0x1E2E340, addresses[index])
            require(pair.factory.read(0x4FC0, "I") == (0x20FF8,), "Lost free space at page seam")
    # Four page-aligned blocks occupy seven pages followed by a free header.
    # A hole retains its own header until its left neighbour absorbs it.
    addresses = [pair.call("malloc", 0x1E2E53E, pages * PAGE - 8, result=True)
                 for pages in (1, 3, 2, 1)]
    require(addresses == [BASE + (480 + i) * PAGE + 4 for i in (0, 1, 4, 6)], "Heap page starts")
    for index, live in ((1, (0, 1, 4, 5, 6, 7)), (2, (0, 1, 6, 7)), (0, (0, 6, 7)), (3, (0,))):
        pair.call("free", 0x1E2E340, addresses[index])
        entries = pair.factory.read(TABLE + 2 * 480, "8H")
        require(tuple(i for i, entry in enumerate(entries) if entry & VALID) == live,
                "Heap coalescing and mapped headers")
    for _ in range(512):
        if blocks and (len(blocks) > 24 or rng.randrange(2)):
            address = blocks.pop(rng.randrange(len(blocks)))
            pair.call("free", 0x1E2E340, address)
        else:
            name, pc = rng.choice((("malloc", 0x1E2E53E), ("heap_zero", 0x1E2E520)))
            length = rng.randrange(1, 1300)
            address = pair.call(name, pc, length, result=True)
            require(address != 0, "Unexpected exhaustion in heap trace")
            if name == "heap_zero":
                require(pair.factory.load(address, length) == bytes(length), "Zeroed allocation")
            data = rng.randbytes(length)
            for machine in pair.both:
                machine.store(address, data)
            blocks.append(address)
    for address in blocks:
        pair.call("heap_release", 0x1E2E22A, address)
    require(pair.factory.read(0x4FC0, "I") == (0x20FF8,), "Heap did not coalesce")
    return pair.results()


def compare_faults(elf, app):
    """Stop at the first P33 reset write unless explicitly testing a delayed reset."""
    from collections import Counter
    from events import CURRENT, DISPATCHER, QUEUE, prepare_events
    from kernel import seed_scheduler
    from memory import POOL, STACKS, Stacks
    from nor import LOCK
    from p33 import WRITE

    class Reset(Exception):
        pass

    class Faults(Stacks):
        reset_at = 1
        resets = 0

        def p33_access(self, op, address, value):
            if op == WRITE and address == 0xA0 and value & 16:
                self.resets += 1
                if self.resets == self.reset_at:
                    raise Reset

    counts = Counter()
    reached = set()
    cases = (
        ("memory_layout_fault", 0x1E299C2, (), "memory_layout_fault", 0x1E299C2),
        ("mmu_map", 0xD86, (BASE, 942 * PAGE), "page_map_fault", 0x1E299C6),
        ("mmu_extend", 0x107C, (BASE, 942 * PAGE), "page_map_fault", 0x1E299C6),
        ("mmu_map", 0xD86, (BASE, PAGE), "page_map_fault", 0x1E299C6),
        ("mmu_unmap", 0xE86, (BASE, PAGE), "page_release_fault", 0x1E299CA),
        ("mmu_trim", 0xF8A, (BASE, PAGE), "page_release_fault", 0x1E299CA),
        ("heap_allocate", 0x1E2E342, (960 * PAGE,), "page_map_fault", 0x1E299C6),
        ("stack_allocate", 0x1E2E54A, (481 * PAGE,), "allocation_fault", 0x1E299CE),
        ("stack_fault", 0x1E29A16, (), "stack_fault", 0x1E29A16),
        ("update_restart", 0x1E03B68, (0,), "p33_reset", 0x198),
    )

    def start(*windows):
        pair = MemoryPair(elf, app, ((STACKS, 204), *windows), Faults)
        for cpu in pair.both:
            cpu.start_stacks()
        return pair

    def check(pair, name, address, args, fault, entry, *, budget=23000):
        for cpu in pair.both:
            cpu.tracing = True
            cpu.visited.clear()
            try:
                cpu.call(cpu.symbols.get(name, address), *args, budget=budget)
            except Reset:
                require(cpu.symbols.get(fault, entry) in cpu.visited, f"Wrong reset path for {name}")
            else:
                raise AssertionError(f"Expected a reset from {name}")
        pair.check(fault)
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "P33 reset sequence")
        counts.update(pair.counts)
        reached.update(pair.factory.coverage())

    def delayed(pair, name, address, args, fault, entry):
        for cpu in pair.both:
            cpu.reset_at = 2
            cpu.tracing = True
            cpu.visited.clear()
        pair.call(name, address, *args)
        for cpu in pair.both:
            require(cpu.resets == 1 and cpu.symbols.get(fault, entry) in cpu.visited,
                    f"Expected one delayed reset from {name}")
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "Delayed reset sequence")
        counts.update(pair.counts)
        reached.update(pair.factory.coverage())

    for name, address, args, fault, entry in cases:
        # Releasing a page already marked free first trips the bitmap
        # guard. If reset is delayed the zero usage count trips a second
        # guard before removing the tag or decrementing the count.
        for reset_at in ((1, 2) if fault == "page_release_fault" else (1,)):
            pair = start()
            if args == (BASE, PAGE):
                # A valid translation to a page still in the free bitmap.
                for cpu in pair.both:
                    cpu.write(TABLE, "H", VALID | 0x5E0)
                    cpu.reset_at = reset_at
            check(pair, name, address, args, fault, entry)
            if fault == "page_release_fault":
                for cpu in pair.both:
                    require(cpu.resets == reset_at and cpu.read(POOL + 216, "H") == (0,),
                            "Page count at release fault")
                    require(cpu.read(TABLE, "H") == (VALID | 0x5E0,), "Premature page removal")

    # Damage only the usage count on a real mapping. A delayed reset
    # lets the release finish. The 16-bit count wraps and heap unmapping
    # retains the page number, whereas stack trimming clears the whole tag.
    for name, address in (("mmu_unmap", 0xE86), ("mmu_trim", 0xF8A)):
        pair = start()
        pair.call("mmu_map", 0xD86, BASE, PAGE, result=True)
        tag, = pair.factory.read(TABLE, "H")
        require(tag & VALID and pair.factory.read(POOL + 216, "H") == (1,), "Mapped page")
        for cpu in pair.both:
            cpu.write(POOL + 216, "H", 0)
        delayed(pair, name, address, (BASE, PAGE), "page_release_fault", 0x1E299CA)
        expected = tag & ~VALID if name == "mmu_unmap" else 0
        for cpu in pair.both:
            require(cpu.read(POOL + 216, "H") == (0xFFFF,), "Page release count after reset")
            require(cpu.read(TABLE, "H") == (expected,) and cpu.regs[MMU] == 1,
                    "Page release tag and write protection after reset")

    # If reset is delayed, exhaustion returns MAP_FAILED without installing
    # any part of the requested range. The pool has 941 physical pages.
    for name, entry in (("mmu_map", 0xD86), ("mmu_extend", 0x107C)):
        pair = start()
        for cpu in pair.both:
            cpu.reset_at = 2
            cpu.visited.clear()
        result = pair.call(name, entry, BASE, 942 * PAGE, result=True)
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "MMU reset sequence")
        for cpu in pair.both:
            require(result == 0xFFFFFFFF and cpu.resets == 1, "Exhausted MMU request")
            require(cpu.load(TABLE, 3072) == bytes(3072), "No partial map after exhaustion")
        counts.update(pair.counts)
        reached.update(pair.factory.coverage())

    # The heap reserves a header at each end. A 960-page request fails
    # while mapping the payload. A 940-page block uses all 939 remaining
    # pages, leaving none for the next free header. Stop at the allocator's
    # own reset request, before it can touch an unmapped page.
    for size, mapped in ((960 * PAGE, 2), (940 * PAGE - 8, 941)):
        pair = start((0x4FB8, 12), (0x117A8, 8))
        for cpu in pair.both:
            cpu.reset_at = 2
        check(pair, "heap_allocate", 0x1E2E342, (size,), "allocation_fault", 0x1E299CE,
              budget=200000)
        for cpu in pair.both:
            require(cpu.symbols.get("page_map_fault", 0x1E299C6) in cpu.visited,
                    "MMU requested reset before allocator")
            require(sum(bool(tag & VALID) for tag in cpu.read(TABLE, "1536H")) == mapped,
                    "Mapped pages at allocation failure")

    # A failed charger initialization requests reset before the next
    # device. Keep the board registry and check its node and config.
    pair = start()
    for cpu in pair.both:
        node = cpu.symbols.get("devices", 0x1E29874)
        ops, = cpu.read(node+4, "I")
        init, = cpu.read(ops+4, "I")
        cpu.hook(init, lambda n, arg, *_, m=cpu: m.events.append((n, arg)) or -1)
    check(pair, "devices_start", 0x1E29934, (), "p33_reset", 0x198)
    for cpu in pair.both:
        node = cpu.symbols.get("devices", 0x1E29874)
        require(cpu.events == [(node, cpu.read(node+8, "I")[0])], "Device init arguments")

    # Remote application submission needs an 80-byte completion
    # semaphore even when the event registration has succeeded.
    pair = start()
    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("event_register", 0x1E2A152), lambda *_: 1)
        cpu.hook(cpu.symbols.get("malloc", 0x1E2E53E),
                 lambda size, *_, m=cpu: m.events.append(size) or 0)
    check(pair, "application_start", 0x1E2B32E, (), "p33_reset", 0x198)
    for cpu in pair.both:
        require(cpu.events == [80], "Completion semaphore allocation")

    # The event task needs one persistent semaphore and another for
    # each dispatched event. Deny either allocation at the heap boundary.
    for pending in (False, True):
        ready = 0x1D000
        pair = start((DISPATCHER, 36), (CURRENT, 20), (QUEUE, 292), (ready, 80))
        if pending:
            for cpu in pair.both:
                prepare_events(cpu)
                cpu.write(ready, "5I", 4, 0x43484700, 1, 2, 3)
            pair.call("event_post", 0x1E2A1F8, ready)
        for cpu in pair.both:
            def allocate(size, *_, m=cpu):
                m.events.append(size)
                return ready if pending and len(m.events) == 1 else 0

            cpu.hook(cpu.symbols.get("malloc", 0x1E2E53E), allocate)
        check(pair, "event_task", 0x1E2A274, (), "event_abort", 0x1E2A14E)
        for cpu in pair.both:
            require(cpu.events == [80]*(1+pending), "Event semaphore allocation")
            require(cpu.read(DISPATCHER+20, "I") == (ready if pending else 0,),
                    "Only an allocated wake semaphore is published")
            if pending:
                require(cpu.read(CURRENT, "5I") == (4, 0x43484700, 1, 2, 3),
                        "Event received before completion allocation")

    # A missing flash configuration must request reset while the driver
    # owns its mutex, before the partition map is read.
    pair = start((LOCK, 80))
    for cpu in pair.both:
        seed_scheduler(cpu)
    pair.call("mutex_create", 0x21C2, LOCK)
    check(pair, "flash_control", 0x1E0CE2C, (0x40045601, 0), "flash_reset", 0x1E0CE28)

    # A missing configuration must bypass the scheduler. A configured
    # worker can also fail in task_spawn. Both paths request a warm reset.
    name = 0x7200
    for task in (b"missing", b"usb_msd"):
        pair = start((name, 16))
        for cpu in pair.both:
            cpu.write(name, "16s", task)
            cpu.spawn_requests = []

            def fail(entry, priority, words, capacity, machine=cpu):
                argument, = machine.read(machine.cpu.get_reg("sp"), "I")
                machine.spawn_requests.append((entry, priority, words, capacity, argument))
                return 1

            cpu.hook(cpu.symbols.get("task_spawn", 0x23A6), fail)
        check(pair, "task_launch", 0x1E29986, (0x1DF0080, name),
              "task_launch_failed", 0x1E29982)
        expected = [(0x1DF0080, 3, 1024, 512, name)] if task == b"usb_msd" else []
        for cpu in pair.both:
            require(cpu.spawn_requests == expected, "Task configuration lookup")

    # A partial mailbox record must request reset when flushed. Send
    # only the header of a one-word user message through the queue API.
    # If the first reset is delayed the incomplete record is still
    # missing its argument. The flush must request reset again.
    for stop in (1, 2):
        pair = start((name, 16))
        for cpu in pair.both:
            cpu.write(name, "12sI", b"app_core", 0x10000001)
        pair.call("mailbox_init", 0x279C)
        pair.call("task_launch", 0x1E29986, 0x1DF0080, name, budget=20000)
        task = pair.call("task_find", 0x14EA, name, result=True)
        queue = pair.call("mailbox_find", 0x1552, task, result=True)
        require(task and queue, "Mailbox missing before flush")
        pair.windows += ((queue, 80 + 128),)
        require(pair.call("queue_send", 0x1D78, queue, name + 12, result=True),
                "Enqueue message header")
        for cpu in pair.both:
            cpu.reset_at = stop
        check(pair, "task_flush", 0x25A2, (), "p33_reset", 0x198)
        require(pair.factory.read(queue + 56, "I") == (0,), "Partial record consumed")
        require(all(cpu.resets == stop for cpu in pair.both), "Reset count after partial record")

    # Reservation slots can run out while most virtual pages are still free.
    pair = start()
    for _ in range(15):
        pair.call("stack_allocate", 0x1E2E54A, PAGE, result=True)
    check(pair, "stack_allocate", 0x1E2E54A, (PAGE,), "allocation_fault", 0x1E299CE)

    # With a delayed reset, the sixteenth request can still map its
    # top page, even though no reservation slot can record it. If all
    # 480 virtual pages are already occupied, exhaustion is signalled
    # again while scanning the full reservation array, before any map.
    for pages in (1, 32):
        pair = start()
        for _ in range(15):
            pair.call("stack_allocate", 0x1E2E54A, pages*PAGE, result=True, budget=20000)
        reservations = pair.factory.load(STACKS+80, 124)
        if pages == 1:
            delayed(pair, "stack_allocate", 0x1E2E54A, (PAGE,), "allocation_fault", 0x1E299CE)
            require(pair.factory.read(TABLE+30, "H")[0] & VALID and
                    pair.factory.read(POOL + 216, "H") == (16,), "Final stack page")
        else:
            for cpu in pair.both:
                cpu.reset_at = 2
            check(pair, "stack_allocate", 0x1E2E54A, (PAGE,), "allocation_fault", 0x1E299CE)
            require(pair.factory.read(POOL + 216, "H") == (15,), "Extra stack mapping")
        require(pair.factory.load(STACKS+80, 124) == reservations, "Reservation table changed")

    # Take the second page away after the first bit has been cleared.
    # The scan found three consecutive pages, but reservation rechecks
    # each bit. Delay reset to observe the subsequent booking and mapping.
    class StaleBitmap(Faults):
        pending = False

        def run(self, count):
            if not self.pending:
                return super().run(count)
            steps = super().run(1)
            word, = self.read(STACKS, "I")
            if word & 7 == 6:
                self.write(STACKS, "I", word & ~2)
                self.pending = False
            return steps

    pair = MemoryPair(elf, app, ((STACKS, 204),), StaleBitmap)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.pending = True
    delayed(pair, "stack_allocate", 0x1E2E54A, (3*PAGE,), "allocation_fault", 0x1E299CE)
    for cpu in pair.both:
        require(not cpu.pending and not cpu.read(STACKS, "I")[0] & 7 and
                cpu.read(STACKS+80, "II") == (BASE, 3*PAGE), "Reservation after conflict")
        require(cpu.read(TABLE+4, "H")[0] & VALID and cpu.read(POOL + 216, "H") == (1,),
                "Conflicting reservation must map only its top page")

    # A stale free bit conflicts with the reservation. With reset
    # delayed, release still has to drop the physical page exactly once.
    pair = start()
    base = pair.call("stack_allocate", 0x1E2E54A, PAGE, result=True)
    for cpu in pair.both:
        bitmap, = cpu.read(STACKS, "I")
        require(base == BASE and not bitmap & 1 and cpu.read(TABLE, "H")[0] & VALID,
                "First stack page not reserved")
        cpu.write(STACKS, "I", bitmap | 1)
    delayed(pair, "stack_release", 0x1E2E636, (base,), "allocation_fault", 0x1E299CE)
    for cpu in pair.both:
        require(cpu.read(STACKS + 200, "B") == (0,) and cpu.read(POOL + 216, "H") == (0,)
                and not cpu.read(TABLE, "H")[0] & VALID, "Stack page still owned")

    def allocation():
        pair = start((0xB55C, 256))
        pool = pair.call("buffer_init", 0x1E2AFD6, 0xB55C, 256, result=True)
        data = pair.call("buffer_alloc", 0x1E2AC18, pool, 32, result=True)
        require(data, "Missing allocation for guard check")
        return pair, pool, data

    # Damage each guard in turn on an otherwise live allocation. For pop
    # the packet must already be linked when its guard is lost.
    for name, entry in (("buffer_check", 0x1E2AD0C), ("buffer_release", 0x1E2AD56),
                        ("buffer_shrink", 0x1E2AEB6), ("buffer_push", 0x1E2B038),
                        ("buffer_pop", 0x1E2B12A)):
        for header, offset in (("pool", 0), ("pool", 40), ("buffer", -28), ("buffer", -8)):
            pair, pool, data = allocation()
            args = (data,)
            if name == "buffer_pop":
                pair.call("buffer_push", 0x1E2B038, data)
                args = (pool,)
            elif name == "buffer_shrink":
                args = (data, 16)
            for cpu in pair.both:
                cpu.write((pool if header == "pool" else data) + offset, "I", 0)
            check(pair, name, entry, args, "buffer_fault", 0x1E2AD08)

    # Push rechecks both headers under the interrupt lock and after linking
    # the packet. Delay the P33 reset until each successive check fires.
    for reset_at in (2, 3):
        for offset in (0, 40, -28, -8):
            pair, pool, data = allocation()
            for cpu in pair.both:
                cpu.reset_at = reset_at
                cpu.write((pool if offset >= 0 else data) + offset, "I", 0)
            check(pair, "buffer_push", 0x1E2B038, (data,), "buffer_fault", 0x1E2AD08)
            head = pool + 4
            link = data - 24
            for cpu in pair.both:
                require(cpu.resets == reset_at and cpu.read(data - 11, "B") == (1,),
                        "Queue guard failed before the channel was published")
                expected = link if reset_at == 3 else head
                require(cpu.read(head, "II") == (expected, expected), "Pool queue at reset")
                expected = head if reset_at == 3 else link
                require(cpu.read(link, "II") == (expected, expected), "Packet links at reset")

    # The shrink guard compares the rounded request with the full block
    # including its header. The first byte above that span must reset.
    pair, pool, data = allocation()
    span = pair.call("buffer_size", 0x1E2AE58, data, result=True)
    require(span == 28 + 32, "Live block span")
    check(pair, "buffer_shrink", 0x1E2AEB6, (data, span + 1), "buffer_fault", 0x1E2AD08)

    pair, pool, data = allocation()
    before = pair.factory.load(pool, 256)
    delayed(pair, "buffer_shrink", 0x1E2AEB6, (data, span + 1), "buffer_fault", 0x1E2AD08)
    require(pair.factory.load(pool, 256) == before, "Oversized shrink changed the pool")

    # One past each short port, then unassigned RTC and auxiliary codes.
    for pin in (28, 40, 53, 56, 60, 65, 255):
        pair = start((0x72DC, 32))
        for cpu in pair.both:
            cpu.write(0x18000, "4B", 1, 1, 2, pin)
        check(pair, "wake_pin_configure", 0x1E0AF44, (2, 0x18000), "wake_pin_fault", 0x1E0AECC)
    return counts, reached
