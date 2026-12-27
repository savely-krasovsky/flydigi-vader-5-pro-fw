"""Decode the factory instruction map used to interpret PI32v2 execution traces."""

import struct
from collections import defaultdict

from pi32v2_emu.encoding import TABLE

from machine import DATA, FLASH, Machine, require
from trace_slots import byte_ranges

# Half-open CPU addresses. Keep mixed application / library sections
# together. A name describes the code in the area, not its provenance.
REGIONS = (
    (0x0000040, 0x00028DE, "Kernel and RAM drivers"),
    (0x1E000C0, 0x1E0E44C, "Board, USB and storage"),
    (0x1E0E44C, 0x1E0F6BE, "Shared utilities"),
    (0x1E0F6BE, 0x1E139FC, "Host and profiles"),
    (0x1E139FC, 0x1E1437A, "C runtime"),
    (0x1E168E2, 0x1E17B06, "Radio and clocks"),
    (0x1E17B12, 0x1E17BE6, "Radio and clocks"),
    (0x1E17C10, 0x1E1850C, "HCI controller"),
    (0x1E18530, 0x1E1A886, "LE radio"),
    (0x1E1A900, 0x1E1C930, "LE link layer"),
    (0x1E1C952, 0x1E20B88, "Classic link manager"),
    (0x1E21078, 0x1E216C4, "Classic link manager"),
    (0x1E21834, 0x1E2972C, "Classic radio and TWS"),
    (0x1E29844, 0x1E29874, "System and drivers"),
    (0x1E29880, 0x1E2CAB6, "System and drivers"),
    (0x1E2CB98, 0x1E2D3AE, "Pairing libraries"),
    (0x1E2D522, 0x1E2DE74, "Pairing libraries"),
    (0x1E2DED4, 0x1E2E22A, "Pairing libraries"),
    (0x1E2E22A, 0x1E2ED06, "System and drivers"),
    (0x1E2ED4C, 0x1E2F282, "System and drivers"),
)


def branch_target(pc, form, raw):
    """Read the signed PC-relative displacement in instruction halfwords."""
    spec = form["fields"]["n"]
    require(spec["kind"] == "simm" and spec["scale"] == 2, "Unexpected jump encoding")
    letters = spec.get("letters", "n")
    words = "".join(form["encoding"])
    bits = "".join(f"{word:016b}" for word, in struct.iter_unpack("<H", raw))
    field = "".join(b for letter in letters for k, b in zip(words, bits) if k == letter)
    offset = int(field, 2) - (int(field[0]) << len(field))
    return (pc + len(raw) + offset * 2) & 0x1FFFFFF


def switch_table(cpu, start, limit, width):
    """The first case body bounds the inline table including byte padding."""
    end = limit
    targets = set()
    pos = start
    while pos < end:
        displacement = int.from_bytes(cpu.peek(pos, width), "little")
        pos += width
        if not displacement:
            require(width == 1 and pos == end, f"Unexpected zero switch case at {pos-width:#x}")
            continue
        target = start + 2 * displacement
        require(pos <= target < limit, f"Invalid switch case at {pos-width:#x}")
        targets.add(target)
        end = min(end, target)
    require(targets and pos == end, f"Unbounded table at {start:#x}")
    return end, targets


def instructions(cpu, start, end):
    """Decode a half-open range, stepping over inline jump tables."""
    pc = start
    while pc < end:
        kind, size = cpu.decode(pc)
        require(kind and size and pc+size <= end, f"Instruction at {pc:#x}")
        following = pc + size
        cases = ()
        if kind in ("tbb", "tbh"):
            following, cases = switch_table(cpu, following, end, 1 if kind == "tbb" else 2)
        yield pc, kind, size, following, cases
        pc = following


def survey(app):
    """Return code by region, instruction count and the file offsets of inline tables."""
    cpu = Machine(app=app).cpu
    starts, targets = set(), set()
    regions = defaultdict(set)
    previous = 0
    tables = set()
    for start, end, title in REGIONS:
        require(previous <= start < end and not (start | end) & 1, title)
        previous = end
        for pc, kind, size, following, cases in instructions(cpu, start, end):
            starts.add(pc)
            form = TABLE[kind]
            if form["syntax"].endswith(("call {n}", "goto {n}")):
                targets.add(branch_target(pc, form, cpu.peek(pc, size)))
            offset = pc - FLASH if pc >= FLASH else DATA - FLASH + pc
            regions[title].update(range(offset, offset+size))
            tables.update(range(offset+size, offset+following-pc))
            targets.update(cases)
    unknown = sorted(t for t in targets - starts if not 0x110000 <= t < 0x120000)
    require(not unknown, f"Targets outside instruction boundaries: {list(map(hex, unknown[:5]))}")
    require(sum(map(len, regions.values())) == len(set().union(*regions.values())),
            "Overlapping instruction regions")
    return regions, len(starts), tables


def coverage_by_area(areas, visited, paired):
    """Count only factory instructions observed on this link, once per byte."""
    require(paired <= visited, "Untraced parallel slot")
    mapped = set().union(*areas.values())
    require(visited <= mapped, "Execution outside factory instruction map")
    return {
        name: dict(bytes=len(code), visited=len(code & visited), parallel_bytes=len(code & paired),
                   unvisited_ranges=byte_ranges(code - visited))
        for name, code in areas.items()
    }
