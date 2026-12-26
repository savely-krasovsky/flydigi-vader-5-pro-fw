"""Expand traced PCs into the instruction bytes visited in a PI32v2 step."""

from pi32v2_emu import forms
from pi32v2_emu.emu import F_PAIR

from machine import DATA, DATA_SIZE, FLASH, require


def byte_ranges(offsets):
    """Merge adjacent visited bytes into half-open application file ranges."""
    ranges = []
    for pos in sorted(offsets):
        if not ranges or pos != ranges[-1][1]:
            ranges.append([pos, pos+1])
        else:
            ranges[-1][1] += 1
    return ranges


def parallel_slots(cpu, traced):
    """Find paired operations whose own addresses are absent from the PC trace.

    The emulator reports one PC for both slots. A conditional block can
    predicate a whole step off, so this measures reachability in the trace.
    """
    paired = {name for name, flags, _ in forms() if flags & F_PAIR}
    extra = set()
    boundary = DATA - FLASH
    for start, end in byte_ranges(traced):
        while start < end:
            pc = FLASH + start if start < boundary else start - boundary
            kind, size = cpu.decode(pc)
            require(kind and size and start+size <= end, f"Incomplete PC range at {pc:#x}")
            start += size
            while kind in paired:
                pc += size
                limit = DATA if pc >= FLASH else DATA_SIZE
                require(pc < limit, "Pair beyond image")
                kind, size = cpu.decode(pc)
                require(kind and size and pc+size <= limit, f"Invalid second slot at {pc:#x}")
                offset = pc-FLASH if pc >= FLASH else boundary+pc
                extra.update(range(offset, offset+size))
    return extra - traced
