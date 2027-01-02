"""Compare page ownership, table entries, failure results and MMU writes."""

import itertools
import random
from collections import Counter

from addresses import at, field, size
from app_stages import isolate_app_core
from baseband import register_value, registers
from events import CURRENT, DISPATCHER, QUEUE, prepare_events
from kernel import (LOCK_DEPTH, RUNNING, SCHEDULER_WINDOWS, SELECTED, TASKS,
                    seed_scheduler)
from machine import OK, RETURN, VECTORS, require
from memory import (BASE, MMU, PAGE, POOL_WINDOWS, STACKS, SWI_CLEAR, TABLE, VALID, Memory,
                    Stacks)
from nor import LOCK
from p33 import WRITE
from test_diff_kernel import KernelPair


class MemoryPair(KernelPair):
    def __init__(self, elf, app, windows=(), model=Memory):
        super().__init__(elf, app, (*POOL_WINDOWS, *windows), model)

    def check(self, name):
        super().check(name)
        require(self.factory.regs == registers(self.rebuilt), f"{name}: MMU registers")
        writes = [(a, register_value(self.rebuilt, a, v)) for a, v in self.rebuilt.writes]
        require(self.factory.writes == writes, f"{name}: MMU access order")
        if name == "mmu_move":
            require(self.factory.writes == [(MMU, 0x11), (MMU, 1)], "MMU tag write gate")
        for cpu in self.both:
            cpu.writes.clear()


def interrupt_move(machine, destination, nested):
    """Request a timer IRQ while the first of two tags exists in both slots."""
    core = machine.cpu
    line = 35
    machine.write(VECTORS + 4 * line, "I", machine.symbols["sleep_system_irq"])
    core.irq_setup(VECTORS, 60)
    core.irq_config(line, True, 3)
    core.set_reg("icfg", 0x300)
    if nested:
        machine.call("local_irq_disable")
        machine.call("local_irq_disable")
    core.set_reg("sp", machine.call_stack)
    # Keep the interrupt stack clear of the active mmu_move frame.
    core.set_reg("ssp", machine.call_stack - 128)
    core.set_reg("rets", RETURN)
    start = machine.symbols["mmu_move"]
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
        start = machine.symbols["local_irq_enable"]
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
        # The first timer instruction pushes RETI, RETS and PSR.
        saved_pc, caller, _ = machine.read(core.get_reg("sp"), "3I")
        require(saved_pc == core.get_reg("reti") and core.decode(saved_pc - 2) == ("sti", 2),
                "The pending IRQ must come right after STI")
        require(caller == RETURN and core.get_reg("usp") == machine.call_stack,
                "IRQ saved the outer unlock caller")
        require(core.get_reg(2) == 0xABCD1234, "Unlock changed an argument of its caller")
    require(machine.regs[MMU] == (1 if nested else 0x11), "MMU gate at IRQ entry")
    require(machine.load(TABLE, 4) == bytes(4) and machine.load(target, 4) == tags,
            "IRQ observed a partially moved batch")
    machine.resume(start, 5000)
    require(core.get_reg("icfg") == 0x300, "MMU IRQ return")


def empty_before_startup(elf, app):
    # Exercise the public API on an empty physical range. Normal kernel
    # startup installs the virtual window before any real page allocation.
    class ColdMemory(Memory):
        watched = ((0, PAGE), (TABLE, 3072))

    pair = KernelPair(elf, app, POOL_WINDOWS, ColdMemory)
    for cpu in pair.both:
        cpu.store(TABLE, b"\xff"*3072)
    windows = (*POOL_WINDOWS, (0, PAGE))
    snapshots = [tuple(cpu.load(a, n) for a, n in windows) for cpu in pair.both]
    for name in ("vmalloc_", "mmu_extend", "vfree_", "mmu_trim", "mmu_move"):
        args = (0, 0, 0) if name == "mmu_move" else (0, 0)
        mapping = name in ("vmalloc_", "mmu_extend")
        result = pair.call(name, *args, result=mapping)
        if mapping:
            require(result == 0xffffffff, "Zero-length mapping returns MAP_FAILED")
        # Only the stack helpers open the table write gate unconditionally.
        writes = [(MMU, 16), (MMU, 0)] if name in ("mmu_trim", "mmu_move") else []
        for cpu, before in zip(pair.both, snapshots, strict=True):
            require(cpu.regs[MMU] == 0 and cpu.writes == writes, "Keep MMU disabled")
            cpu.writes.clear()
            require(tuple(cpu.load(a, n) for a, n in windows) == before,
                    "Empty range leaves the page pool and tags untouched")
            require(not cpu.watch.events, "No page tag accesses")
    for cpu in pair.both:
        cpu.start_mmu()
    pair.check("MMU startup after empty ranges")
    require(pair.call("vmalloc_", BASE, PAGE, result=True) == BASE, "Map first virtual page")
    require(pair.factory.read(TABLE, "H")[0] & VALID, "First virtual tag")
    pair.call("vfree_", BASE, PAGE)
    require(not (pair.factory.read(TABLE, "H")[0] & VALID), "Release first virtual page")
    return pair.results()


def test_memory(elf, app):
    pair = MemoryPair(elf, app)
    for machine in pair.both:
        machine.cpu.poke(TABLE, bytes([0xFF]) * 3072)
        machine.start_mmu()
    pair.check("MMU setup")
    pair.call("vmalloc_", BASE, PAGE, result=True)
    for machine in pair.both:
        machine.start_mmu()
        require(not machine.writes, "Second startup reset the page table")
        require(machine.read(TABLE, "H")[0] & VALID, "Second startup discarded a mapping")
    pair.check("MMU already initialized")
    pair.call("vfree_", BASE, PAGE)

    rng = random.Random(0xD86)
    for word in (0, *(1 << n for n in range(32)), 0xFFFFFFFF):
        pair.call("ucPortCountLeadingZeros", word, result=True)
    for length in (0, 1, 127, 128, 129, 4096, 8192):
        pair.call("vmalloc_", BASE + 1, length, result=True)
        pair.call("vfree_", BASE + 1, length)
        pair.call("vfree_", BASE + 1, length)
    # Heap operations preserve the two reserved bits, while a stack
    # extension installs an entirely new tag.
    for machine in pair.both:
        machine.write(TABLE, "2H", 0xC123, 0x8004)
    pair.call("vmalloc_", BASE, 2 * PAGE, result=True)
    pair.call("vfree_", BASE, 2 * PAGE)
    pair.call("mmu_extend", BASE + PAGE, PAGE, result=True)
    pair.call("mmu_trim", BASE, 2 * PAGE)
    pair.call("mmu_trim", BASE + PAGE, PAGE)

    for _ in range(50):
        pages = rng.randrange(1, 35)
        src = BASE + PAGE * rng.randrange(50)
        dst = BASE + PAGE * rng.randrange(100, 150)
        pair.call("mmu_extend", src, pages * PAGE, result=True)
        pair.call("mmu_move", dst, src, pages * PAGE)
        pair.call("mmu_trim", dst, pages * PAGE)
    # REP skips a zero count and processes up to 32 tags per batch.
    # Only the byte count rounds up. Both cursors start at the page
    # containing the given address, even for an unaligned argument.
    dest = BASE + 512 * PAGE
    lengths = (0, 1, 31 * PAGE, 32 * PAGE, 32 * PAGE + 1, 257 * PAGE)
    for flags, length in itertools.product((0x100, 0x200, 0x300), lengths):
        pages = (length + PAGE - 1) // PAGE
        pair.call("mmu_extend", BASE, length, result=True, budget=30000)
        for machine in pair.both:
            machine.cpu.set_reg("icfg", flags)
            if pages:
                tag = machine.read(TABLE, "H")[0]
                machine.write(TABLE, "H", tag | 0xC000)
        tags = pair.factory.load(TABLE, 2 * pages) if pages else b""
        pair.call("mmu_move", dest + PAGE - 1, BASE + 1, length, budget=30000)
        require(pair.factory.cpu.get_reg("icfg") == flags, "MMU move changed IRQ mask")
        if pages:
            require(pair.factory.load(TABLE, 2 * pages) == bytes(2 * pages)
                    and pair.factory.load(TABLE + 2 * 512, 2 * pages) == tags,
                    "MMU transfer including reserved bits")
        pair.call("mmu_trim", dest, length, budget=30000)
    for nested in (False, True):
        pair.call("mmu_extend", BASE, 2 * PAGE, result=True)
        for machine in pair.both:
            interrupt_move(machine, dest, nested)
        pair.check("mmu_move")
        pair.call("mmu_trim", dest, 2 * PAGE)
    pair.call("vmalloc_", BASE, 941 * PAGE, result=True, budget=200000)
    pair.call("vfree_", BASE, 941 * PAGE, budget=200000)
    counts, covered = pair.results()
    calls, reached = empty_before_startup(elf, app)
    return counts + calls, covered | reached


def switch_with_faults(machine, outgoing, incoming):
    """Let each fault return and arrange a new one for the following check."""
    old, = machine.read(outgoing, "I")
    new, = machine.read(incoming, "I")
    guard = machine.read(outgoing + field("Task.stack"), "I")[0] + PAGE
    next_guard = machine.read(incoming + field("Task.stack"), "I")[0] + PAGE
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

    machine.hook("stack_fault", fault)


def test_stacks(elf, app):
    class Switch(Stacks):
        def mmio(self, address, width, write, value):
            if address == SWI_CLEAR:
                self.events.append(("publish", self.read(RUNNING, "I")[0]))
            return super().mmio(address, width, write, value)

    pair = MemoryPair(elf, app, ((STACKS, size("Stacks")), (0x2D000, 0x3000),
                                *SCHEDULER_WINDOWS), Switch)
    for machine in pair.both:
        machine.start_stacks()
    pair.check("stack setup")

    # Fragment and reuse the pool. Include reservations spanning bitmap words.
    allocations = []
    for pages in (2, 4, 19, 15, 3, 11, 31, 7, 32, 17, 5, 53, 60, 8, 5):
        base = pair.call("pvPortVMallocStack", pages * PAGE, result=True)
        allocations.append(base)
    rng = random.Random(0x1E2E54A)
    rng.shuffle(allocations)
    while allocations:
        pair.call("vPortVFreeStack", allocations.pop())

    # The final slot in the bitmap must survive truncation to a 16-bit byte offset.
    for pages in (479, 1):
        base = pair.call("pvPortVMallocStack", pages * PAGE, result=True, budget=23000)
        allocations.append(base)
    require(allocations[-1] == BASE + 479 * PAGE, "Last virtual stack page")
    while allocations:
        pair.call("vPortVFreeStack", allocations.pop(), budget=23000)

    contexts = []
    for i, pages in enumerate((5, 12, 8, 8, 17)):
        base = pair.call("pvPortVMallocStack", pages * PAGE, result=True)
        top = base + pages * PAGE - 4
        sp = pair.call("pxPortInitialiseStack", top, 0x1E00100 + i * 2, 0, result=True)
        task = TASKS + size("Task") * i
        for machine in pair.both:
            machine.write(task, "II", sp, pages * PAGE // 4)
            machine.write(task + field("Task.stack"), "I", base)
        pair.call("uxTaskStack", task, result=True)
        contexts.append(task)
    for machine in pair.both:
        machine.write(RUNNING, "I", contexts[0])
    pair.call("stack_activate", contexts[0])
    for i in (0, 1, 2, 3, 4, 1, 0, 4, 3):
        for machine in pair.both:
            machine.write(SELECTED, "I", contexts[i])
            machine.cpu.set_reg("swi_pending", 1)
        selected = pair.call("stack_switch", result=True)
        require(selected == contexts[i], "Chosen task")
        for machine in pair.both:
            require(machine.events == [("publish", selected)], "Publish before SWI clear")

    # Check expansion, trimming and equal-size transfers after both stack
    # pointers were repaired by a returning reset hook.
    for source, target in ((3, 1), (1, 2), (2, 3)):
        incoming = contexts[target]
        for machine in pair.both:
            switch_with_faults(machine, contexts[source], incoming)
        selected = pair.call("stack_switch", result=True)
        require(selected == incoming, "Chosen task after stack faults")
        for machine in pair.both:
            require(machine.events == ["fault"] * 3 + [("publish", incoming)],
                    "Check both pointers, then the old guard, then publish")
            guard = machine.read(incoming + field("Task.stack"), "I")[0] + PAGE
            require(machine.read(guard, "I") == (0x5A5A5A5A,), "Restore incoming stack guard")
    return pair.results()


def test_heap(elf, app):
    # Include the physical pages touched by these traces. The test call stack
    # resides below the pool. The MMU windows include unmapped pages as well.
    pair = MemoryPair(elf, app, ((at("heap_end"), 12), (at("free_list"), 8),
                                 (0x20000, 0xBF00), (0x2CC00, 0x3380)), Stacks)
    for machine in pair.both:
        machine.start_stacks()
    rng = random.Random(0x1E2E342)
    blocks = []
    for length in (0, 1, 4, 8, 16, 120, 124, 127, 128, 129, 255, 4096, 0x5A5A0000, 0xFFFFFFFF):
        address = pair.call("pvPortMalloc", length, result=True, budget=30000)
        if length == 0:
            require(address == BASE + 480 * PAGE + 4, "First zero-length allocation")
            require(pair.factory.read(address - 4, "I") == (0x5A5A0008,), "Minimum heap block")
        pair.call("vPortFree", address, budget=30000)
    # Bit 17 belongs to the allocation marker. A request with only that
    # bit set fits the virtual arena but must fail before mapping a page.
    end, minimum, available = pair.factory.read(at("heap_end"), "III")
    require(available > 0x20000 and minimum == available - 4104, "Heap low watermark")
    address = pair.call("pvPortMalloc", 0x20000, result=True)
    require(not address and pair.factory.read(at("heap_end"), "III") == (end, minimum, available),
            "Marked request changed the heap")
    # A first-fit hole can keep an eight-byte free node, but a four-byte
    # residue has no room for a link and stays with the allocated block.
    for length, used in ((32, 40), (36, 48), (40, 48)):
        left, hole, right = [pair.call("malloc", block, result=True)
                             for block in (8, 40, 8)]
        pair.call("free", hole)
        replacement = pair.call("pvPortMalloc", length, result=True)
        require(replacement == hole, "Reuse first fitting hole")
        require(pair.factory.read(hole-4, "I") == (0x5A5A0000 | used,), "Split threshold")
        small = pair.call("pvPortMalloc", 0, result=True)
        require(small == (hole+40 if used == 40 else right+16), "Reusable free header")
        for address in (replacement, right, small, left):
            pair.call("vPortFree", address)
        require(pair.factory.read(at("heap_available"), "I") == (available,),
                "First-fit coalescing")
    # Leave 8, 4 or 0 bytes at the end of the first page. A split header
    # needs two words. Free its neighbours in both orders across the seam.
    for first in (112, 116, 120):
        for order in itertools.permutations(range(3)):
            addresses = [pair.call("malloc", length, result=True)
                         for length in (first, 120, 129)]
            require(addresses[1] - addresses[0] == (120 if first == 112 else 128),
                    "Split across MMU pages")
            for index in order:
                pair.call("free", addresses[index])
            require(pair.factory.read(at("heap_available"), "I") == (0x20FF8,),
                    "Lost free space at page seam")
    # Four page-aligned blocks occupy seven pages followed by a free header.
    # A hole retains its own header until its left neighbour absorbs it.
    addresses = [pair.call("malloc", pages * PAGE - 8, result=True)
                 for pages in (1, 3, 2, 1)]
    require(addresses == [BASE + (480 + i) * PAGE + 4 for i in (0, 1, 4, 6)], "Heap page starts")
    for index, live in ((1, (0, 1, 4, 5, 6, 7)), (2, (0, 1, 6, 7)), (0, (0, 6, 7)), (3, (0,))):
        pair.call("free", addresses[index])
        entries = pair.factory.read(TABLE + 2 * 480, "8H")
        require(tuple(i for i, entry in enumerate(entries) if entry & VALID) == live,
                "Heap coalescing and mapped headers")
    for _ in range(512):
        if blocks and (len(blocks) > 24 or rng.randrange(2)):
            address = blocks.pop(rng.randrange(len(blocks)))
            pair.call("free", address)
        else:
            name = rng.choice(("malloc", "zalloc"))
            length = rng.randrange(1, 1300)
            address = pair.call(name, length, result=True)
            require(address != 0, "Unexpected exhaustion in heap trace")
            if name == "zalloc":
                require(pair.factory.load(address, length) == bytes(length), "Zeroed allocation")
            data = rng.randbytes(length)
            for machine in pair.both:
                machine.store(address, data)
            blocks.append(address)
    for address in blocks:
        pair.call("vPortFree", address)
    require(pair.factory.read(at("heap_available"), "I") == (0x20FF8,), "Heap did not coalesce")
    return pair.results()


def test_faults(elf, app):
    """Stop at the first P33 reset write unless explicitly testing a delayed reset."""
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
        ("sbrk", (BASE, 1), "memory_layout_fault"),
        ("sbrk", (BASE + 1, PAGE), "memory_layout_fault"),
        ("vmalloc_", (BASE, 942 * PAGE), "page_map_fault"),
        ("mmu_extend", (BASE, 942 * PAGE), "page_map_fault"),
        ("vmalloc_", (BASE, PAGE), "page_map_fault"),
        ("vfree_", (BASE, PAGE), "page_release_fault"),
        ("mmu_trim", (BASE, PAGE), "page_release_fault"),
        ("pvPortMalloc", (960 * PAGE,), "page_map_fault"),
        ("pvPortVMallocStack", (481 * PAGE,), "allocation_fault"),
        ("stack_fault", (), "stack_fault"),
        ("update_restart", (0,), "p33_soft_reset"),
    )

    def start(*windows):
        pair = MemoryPair(elf, app, ((STACKS, size("Stacks")), *windows), Faults)
        for cpu in pair.both:
            cpu.start_stacks()
        return pair

    def fault_path(pair, cpu, fault):
        if fault == "memory_layout_fault" and cpu is pair.rebuilt:
            return cpu.symbols["sbrk"] in cpu.visited and cpu.symbols["p33_soft_reset"] in cpu.visited
        if fault == "page_release_fault" and cpu is pair.rebuilt:
            return cpu.symbols["pfree"] in cpu.visited and cpu.symbols["p33_soft_reset"] in cpu.visited
        return cpu.symbols[fault] in cpu.visited

    def check(pair, name, args, fault, *, budget=23000):
        for cpu in pair.both:
            cpu.tracing = True
            cpu.visited.clear()
            try:
                if name == "sbrk" and cpu is pair.factory:
                    # The factory inlines both alignment checks. Compare their reset hook.
                    cpu.call(fault)
                else:
                    cpu.call(name, *args, budget=budget)
            except Reset:
                require(fault_path(pair, cpu, fault), f"Wrong reset path for {name}")
            else:
                raise AssertionError(f"Expected a reset from {name}")
        pair.check(fault)
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "P33 reset sequence")
        counts.update(pair.counts)
        reached.update(pair.factory.coverage())

    def delayed(pair, name, args, fault):
        for cpu in pair.both:
            cpu.reset_at = 2
            cpu.tracing = True
            cpu.visited.clear()
        pair.call(name, *args)
        for cpu in pair.both:
            require(cpu.resets == 1 and fault_path(pair, cpu, fault),
                    f"Expected one delayed reset from {name}")
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "Delayed reset sequence")
        counts.update(pair.counts)
        reached.update(pair.factory.coverage())

    for name, args, fault in cases:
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
            check(pair, name, args, fault)
            if fault == "page_release_fault":
                for cpu in pair.both:
                    require(cpu.resets == reset_at and
                            cpu.read(at("physics_mem", "used"), "H") == (0,),
                            "Page count at release fault")
                    require(cpu.read(TABLE, "H") == (VALID | 0x5E0,), "Premature page removal")

    # Damage only the usage count on a real mapping. A delayed reset
    # lets the release finish. The 16-bit count wraps and heap unmapping
    # retains the page number, whereas stack trimming clears the whole tag.
    for name in ("vfree_", "mmu_trim"):
        pair = start()
        pair.call("vmalloc_", BASE, PAGE, result=True)
        tag, = pair.factory.read(TABLE, "H")
        require(tag & VALID and pair.factory.read(at("physics_mem", "used"), "H") == (1,),
                "Mapped page")
        for cpu in pair.both:
            cpu.write(at("physics_mem", "used"), "H", 0)
        delayed(pair, name, (BASE, PAGE), "page_release_fault")
        expected = tag & ~VALID if name == "vfree_" else 0
        for cpu in pair.both:
            require(cpu.read(at("physics_mem", "used"), "H") == (0xFFFF,),
                    "Page release count after reset")
            require(cpu.read(TABLE, "H") == (expected,) and cpu.regs[MMU] == 1,
                    "Page release tag and write protection after reset")

    # If reset is delayed, exhaustion returns MAP_FAILED without installing
    # any part of the requested range. The pool has 941 physical pages.
    for name in ("vmalloc_", "mmu_extend"):
        pair = start()
        for cpu in pair.both:
            cpu.reset_at = 2
            cpu.visited.clear()
        result = pair.call(name, BASE, 942 * PAGE, result=True)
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
    for length, mapped in ((960 * PAGE, 2), (940 * PAGE - 8, 941)):
        pair = start((at("heap_end"), 12), (at("free_list"), 8))
        for cpu in pair.both:
            cpu.reset_at = 2
        check(pair, "pvPortMalloc", (length,), "allocation_fault",
              budget=200000)
        for cpu in pair.both:
            require(cpu.symbols["page_map_fault"] in cpu.visited,
                    "MMU requested reset before allocator")
            require(sum(bool(tag & VALID) for tag in cpu.read(TABLE, "1536H")) == mapped,
                    "Mapped pages at allocation failure")

    # A failed charger initialization requests reset before the next
    # device. Keep the board registry and check its node and config.
    pair = start()
    for cpu in pair.both:
        ops, = cpu.read(cpu.symbols["device_node_begin"] + field("DeviceNode.ops"), "I")
        init, = cpu.read(ops + field("DeviceOps.init"), "I")
        cpu.hook(init, lambda n, arg, *_, m=cpu: m.events.append((n, arg)) or -1)
    check(pair, "devices_init", (), "p33_soft_reset")
    for cpu in pair.both:
        node = cpu.symbols["device_node_begin"]
        config, = cpu.read(node + field("DeviceNode.config"), "I")
        require(cpu.events == [(node, config)], "Device init arguments")

    # Remote application submission needs a completion semaphore
    # even when the event registration has succeeded.
    pair = start()
    for cpu in pair.both:
        isolate_app_core(cpu)
        cpu.hook("register_sys_event_handler", lambda *_: 1)
        cpu.hook("malloc",
                 lambda length, *_, m=cpu: m.events.append(length) or 0)
    check(pair, "app_task_init", (), "p33_soft_reset")
    for cpu in pair.both:
        require(cpu.events == [size("Queue")], "Completion semaphore allocation")

    # The event task needs one persistent semaphore and another for
    # each dispatched event. Deny either allocation at the heap boundary.
    for pending in (False, True):
        ready = 0x1D000
        pair = start((DISPATCHER, size("EventDispatcher")), (CURRENT, size("SystemEvent")),
                     (QUEUE, 292), (ready, size("Queue")))
        if pending:
            for cpu in pair.both:
                prepare_events(cpu)
                cpu.write(ready, "5I", 4, 0x43484700, 1, 2, 3)
            pair.call("event_post", ready)
        for cpu in pair.both:
            def allocate(length, *_, m=cpu):
                m.events.append(length)
                return ready if pending and len(m.events) == 1 else 0

            cpu.hook("malloc", allocate)
        check(pair, "event_task", (), "event_abort")
        for cpu in pair.both:
            require(cpu.events == [size("Queue")]*(1+pending), "Event semaphore allocation")
            require(cpu.read(at("events", "ready"), "I") == (ready if pending else 0,),
                    "Only an allocated wake semaphore is published")
            if pending:
                require(cpu.read(CURRENT, "5I") == (4, 0x43484700, 1, 2, 3),
                        "Event received before completion allocation")

    # A missing flash configuration must request reset while the driver
    # owns its mutex, before the partition map is read.
    pair = start((LOCK, size("Queue")))
    for cpu in pair.both:
        seed_scheduler(cpu)
    pair.call("os_mutex_create", LOCK)
    check(pair, "norflash_ioctl", (0x40045601, 0), "flash_reset")

    # A missing configuration must bypass the scheduler. A configured
    # worker can also fail in os_task_create. Both paths request a warm reset.
    name = 0x7200
    for task in (b"missing", b"usb_msd"):
        pair = start((name, 16))
        for cpu in pair.both:
            cpu.write(name, "16s", task)
            cpu.spawn_requests = []

            def fail(*_, machine=cpu):
                args = machine.arguments("os_task_create", 5 if machine.factory else 6)
                if not machine.factory:
                    require(args[1] == 0, "Unexpected task argument")
                    args = args[:1] + args[2:]
                machine.spawn_requests.append(args)
                return 1

            cpu.hook("os_task_create", fail)
        check(pair, "task_create", (0x1DF0080, 0, name), "p33_soft_reset")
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
        pair.call("mailbox_init")
        pair.call("task_create", 0x1DF0080, 0, name, budget=20000)
        task = pair.call("xTaskGetHandle", name, result=True)
        queue = pair.call("mailbox_find", task, result=True)
        require(task and queue, "Mailbox missing before flush")
        pair.windows += ((queue, size("Queue") + size("TaskInbox")),)
        require(pair.call("xQueueGenericSend", queue, name + 12, 0, 0, result=True),
                "Enqueue message header")
        for cpu in pair.both:
            cpu.reset_at = stop
        check(pair, "task_flush", (), "p33_soft_reset")
        require(pair.factory.read(queue + field("Queue.count"), "I") == (0,),
                "Partial record consumed")
        require(all(cpu.resets == stop for cpu in pair.both), "Reset count after partial record")

    # Reservation slots can run out while most virtual pages are still free.
    pair = start()
    for _ in range(15):
        pair.call("pvPortVMallocStack", PAGE, result=True)
    check(pair, "pvPortVMallocStack", (PAGE,), "allocation_fault")

    # With a delayed reset, the sixteenth request can still map its
    # top page, even though no reservation slot can record it. If all
    # 480 virtual pages are already occupied, exhaustion is signalled
    # again while scanning the full reservation array, before any map.
    for pages in (1, 32):
        pair = start()
        for _ in range(15):
            pair.call("pvPortVMallocStack", pages*PAGE, result=True, budget=20000)
        reservations = pair.factory.load(at("stacks", "slots"), 124)
        if pages == 1:
            delayed(pair, "pvPortVMallocStack", (PAGE,), "allocation_fault")
            require(pair.factory.read(TABLE+30, "H")[0] & VALID and
                    pair.factory.read(at("physics_mem", "used"), "H") == (16,), "Final stack page")
        else:
            for cpu in pair.both:
                cpu.reset_at = 2
            check(pair, "pvPortVMallocStack", (PAGE,), "allocation_fault")
            require(pair.factory.read(at("physics_mem", "used"), "H") == (15,), "Extra stack mapping")
        require(pair.factory.load(at("stacks", "slots"), 124) == reservations,
                "Reservation table changed")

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

    pair = MemoryPair(elf, app, ((STACKS, size("Stacks")),), StaleBitmap)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.pending = True
    delayed(pair, "pvPortVMallocStack", (3*PAGE,), "allocation_fault")
    for cpu in pair.both:
        require(not cpu.pending and not cpu.read(STACKS, "I")[0] & 7 and
                cpu.read(at("stacks", "slots"), "II") == (BASE, 3*PAGE),
                "Reservation after conflict")
        require(cpu.read(TABLE+4, "H")[0] & VALID and
                cpu.read(at("physics_mem", "used"), "H") == (1,),
                "Conflicting reservation must map only its top page")

    # A stale free bit conflicts with the reservation. With reset
    # delayed, release still has to drop the physical page exactly once.
    pair = start()
    base = pair.call("pvPortVMallocStack", PAGE, result=True)
    for cpu in pair.both:
        bitmap, = cpu.read(STACKS, "I")
        require(base == BASE and not bitmap & 1 and cpu.read(TABLE, "H")[0] & VALID,
                "First stack page not reserved")
        cpu.write(STACKS, "I", bitmap | 1)
    delayed(pair, "vPortVFreeStack", (base,), "allocation_fault")
    for cpu in pair.both:
        require(cpu.read(at("stacks", "used"), "B") == (0,) and
                cpu.read(at("physics_mem", "used"), "H") == (0,) and
                not cpu.read(TABLE, "H")[0] & VALID, "Stack page still owned")

    def allocation():
        pool = at("acl_rx_pool")
        pair = start((pool, 256))
        require(pair.call("lbuf_init", pool, 256, 4, 0, result=True) == pool, "Aligned buffer pool")
        data = pair.call("lbuf_alloc", pool, 32, result=True)
        require(pool < data <= pool + 256 - 32, "Missing allocation for guard check")
        return pair, pool, pool + (data - pool)

    # Damage each guard in turn on an otherwise live allocation. For pop
    # the packet must already be linked when its guard is lost.
    pool_guards = field("BufferPool.guard"), field("BufferPool.end_guard")
    buffer_guards = [field(name) - size("Buffer")
                     for name in ("Buffer.guard", "Buffer.entry.end_guard")]
    for name in ("lbuf_free_check", "lbuf_free", "lbuf_realloc", "lbuf_push", "lbuf_pop"):
        for offset in (*pool_guards, *buffer_guards):
            pair, pool, data = allocation()
            args = (data,)
            if name == "lbuf_pop":
                pair.call("lbuf_push", data, 1)
                args = (pool, 1)
            elif name == "lbuf_push":
                args = (data, 1)
            elif name == "lbuf_free_check":
                args = (data, 0)
            elif name == "lbuf_realloc":
                args = (data, 16)
            for cpu in pair.both:
                cpu.write((pool if offset >= 0 else data) + offset, "I", 0)
            check(pair, name, args, "p33_soft_reset")

    # Push rechecks both headers under the interrupt lock and after linking
    # the packet. Delay the P33 reset until each successive check fires.
    for reset_at in (2, 3):
        for offset in (*pool_guards, *buffer_guards):
            pair, pool, data = allocation()
            for cpu in pair.both:
                cpu.reset_at = reset_at
                cpu.write((pool if offset >= 0 else data) + offset, "I", 0)
            check(pair, "lbuf_push", (data, 1), "p33_soft_reset")
            head = pool + field("BufferPool.queue")
            entry = data - size("Buffer") + field("Buffer.entry")
            channels = entry + field("BufferEntry.channels")
            for cpu in pair.both:
                require(cpu.resets == reset_at and cpu.read(channels, "B") == (1,),
                        "Queue guard failed before the channel was published")
                expected = cpu.at(entry if reset_at == 3 else head)
                require(cpu.read(head, "II") == (expected, expected), "Pool queue at reset")
                expected = cpu.at(head if reset_at == 3 else entry)
                require(cpu.read(entry, "II") == (expected, expected), "Packet links at reset")

    # The shrink guard compares the rounded request with the full block
    # including its header. The first byte above that span must reset.
    pair, pool, data = allocation()
    span = pair.call("lbuf_real_size", data, result=True)
    require(span == size("Buffer") + 32, "Live block span")
    check(pair, "lbuf_realloc", (data, span + 1), "p33_soft_reset")

    pair, pool, data = allocation()
    before = pair.factory.load(pool, 256)
    delayed(pair, "lbuf_realloc", (data, span + 1), "p33_soft_reset")
    require(pair.factory.load(pool, 256) == before, "Oversized shrink changed the pool")

    # One past each short port, then unassigned RTC and auxiliary codes.
    for pin in (28, 40, 53, 56, 60, 65, 255):
        pair = start((at("wake_pins"), size("wake_pins")))
        for cpu in pair.both:
            cpu.write(0x18000, "4B", 1, 1, 2, pin)
        check(pair, "wake_pin_configure", (2, 0x18000), "wake_pin_fault")
    return counts, reached
