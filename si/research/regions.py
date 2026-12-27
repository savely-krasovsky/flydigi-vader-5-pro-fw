"""Survey factory instruction bytes independently of matches and test coverage."""

import argparse
import json
import struct
from collections import Counter, defaultdict
from functools import cache
from pathlib import Path

from pi32v2_emu.encoding import TABLE

from machine import DATA, FLASH, Machine, reference, require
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


def direct_calls(cpu, start, length):
    """Static PC-relative calls, in address order. Exclude indirect calls and jumps."""
    return [(pc - start, branch_target(pc, TABLE[kind], cpu.peek(pc, size)))
            for pc, kind, size, _, _ in instructions(cpu, start, start + length)
            if TABLE[kind]["syntax"] == "call {n}"]


def compare_calls(original, built):
    """Count target multiplicity, longest common subsequence and identical call sites."""
    targets = [target for _, target in original]
    linked = [target for _, target in built]
    shared = Counter(targets) & Counter(linked)
    lengths = [0] * (len(linked) + 1)
    for target in targets:
        previous = lengths.copy()
        for i, other in enumerate(linked, 1):
            if target == other:
                lengths[i] = previous[i-1] + 1
            else:
                lengths[i] = max(lengths[i-1], previous[i])
    return dict(original=len(original), built=len(built), shared=sum(shared.values()),
                ordered=lengths[-1], same_offset=len(set(original) & set(built)))


@cache
def gpr_mask(kind):
    """Select only general-purpose register fields in little-endian instruction words."""
    form = TABLE[kind]
    registers = set()
    for name, field in form.get("fields", {}).items():
        spec = field if isinstance(field, dict) else {"kind": field}
        if spec["kind"] in ("gpr", "gpr_hi", "gpr_lo"):
            registers.update(spec.get("letters", name))
    mask = bytearray()
    for word in form["encoding"]:
        bits = "".join("1" if bit in registers else "0" for bit in word)
        mask.extend(struct.pack("<H", int(bits, 2)))
    return bytes(mask)


def compare_instructions(factory, linked, address, length):
    """Classify same-site changes without treating register substitutions as matches."""
    limit = address + length
    original = {pc: kind for pc, kind, *_ in instructions(factory, address, limit)}
    built = same_form = identical = registers = register_bytes = 0
    for pc, kind, size, _, _ in instructions(linked, address, limit):
        built += 1
        if original.get(pc) != kind:
            continue
        same_form += 1
        a, b = factory.peek(pc, size), linked.peek(pc, size)
        if a == b:
            identical += 1
            continue
        delta = bytes(x ^ y for x, y in zip(a, b, strict=True))
        if all((value & ~mask) == 0 for value, mask in zip(delta, gpr_mask(kind), strict=True)):
            registers += 1
            register_bytes += sum(bool(value) for value in delta)
    return dict(original=len(original), built=built, same_form=same_form, identical=identical,
                register_only=registers, register_bytes=register_bytes)


def survey(app):
    cpu = Machine(app=app).cpu
    starts, targets = set(), set()
    regions = defaultdict(set)
    previous = 0
    tables = 0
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
            tables += following - pc - size
            targets.update(cases)
    unknown = sorted(t for t in targets - starts if not 0x110000 <= t < 0x120000)
    require(not unknown, f"Targets outside instruction boundaries: {list(map(hex, unknown[:5]))}")
    return regions, len(starts), tables


def implementation_map(rows, instructions):
    """Project linked definitions onto their disjoint factory function spans."""
    providers = {kind: set() for kind in ("c", "assembly", "sdk", "runtime")}
    covered = set()
    for row in rows:
        kind = row["provider"]
        if kind is None:
            continue
        span = instructions.intersection(range(row["offset"], row["offset"] + row["size"]))
        require(covered.isdisjoint(span), "Multiple providers for the same instruction")
        covered.update(span)
        providers[kind].update(span)
    return providers


def open_code(rows, instructions, visited):
    """Keep all open instruction ranges, even those with complete execution traces."""
    entries = []
    for row in rows:
        if row["status"] == "exact":
            continue
        start = row["offset"]
        code = instructions.intersection(range(start, start + row["size"]))
        if code:
            entries.append(dict(**row, instruction_bytes=len(code), visited=len(code & visited)))
    return sorted(entries, key=lambda entry: (-entry["size"], entry["offset"]))


def execution_gaps(rows, instructions, visited):
    """Group unvisited instruction bytes by their original link range."""
    missing = instructions - visited
    gaps = []
    for row in rows:
        start = row["offset"]
        offsets = missing.intersection(range(start, start + row["size"]))
        if offsets:
            gaps.append(dict(section=row["section"], provider=row["provider"],
                             status=row["status"], bytes=len(offsets), ranges=byte_ranges(offsets)))
            missing.difference_update(offsets)
    if missing:
        # Instruction regions include a few alignment slots between functions.
        gaps.append(dict(section=None, provider=None, status="unassigned", bytes=len(missing),
                         ranges=byte_ranges(missing)))
    return sorted(gaps, key=lambda g: (g["status"] == "exact", -g["bytes"], g["ranges"][0][0]))


def report(app, output):
    regions, count, tables = survey(app)
    mapped = set().union(*regions.values())
    require(sum(map(len, regions.values())) == len(mapped), "Overlapping instruction regions")
    matches = json.loads((output / "matches.json").read_text())
    execution = json.loads((output / "execution.json").read_text())
    visited = {i for start, end in execution["ranges"] for i in range(start, end)}
    require(len(visited) == execution["instruction_bytes"] and visited <= mapped, "Execution map")
    paired = {i for start, end in execution["parallel_ranges"] for i in range(start, end)}
    require(paired <= visited and len(paired) == execution["parallel_bytes"] and
            len(visited - paired) == execution["pc_bytes"], "Parallel slot accounting")
    identical = set()
    for row in matches["ranges"]:
        if row["status"] == "exact":
            identical.update(range(row["offset"], row["offset"] + row["size"]))
    providers = implementation_map(matches["ranges"], mapped)
    native = providers["c"]
    areas = {}
    print(f"{count} instructions, {len(mapped)} bytes, {tables} inline table bytes")
    print(f"{'Region':26} {'Bytes':>7} {'Share':>8} {'C spans':>8} {'Visited':>8} {'Exact':>8}")
    for title, offsets in [*regions.items(), ("All instruction regions", mapped)]:
        counts = {name: len(offsets & entries) for name, entries in providers.items()}
        counts.update(bytes=len(offsets), visited=len(offsets & visited),
                      parallel_bytes=len(offsets & paired),
                      exact=len(offsets & identical), c_visited=len(offsets & native & visited),
                      c_exact=len(offsets & native & identical))
        counts["exact_visited"] = len(offsets & identical & visited)
        areas[title] = counts
        print(f"{title:26} {len(offsets):7} {len(offsets)/len(mapped):8.2%} "
              f"{counts['c']:8} {counts['visited']:8} {counts['exact']:8}")
    for name, entries in providers.items():
        print(f"{name:>8} spans: {len(entries):6} bytes ({len(entries)/len(mapped):.2%} of mapped "
              f"code), {len(entries & visited)} visited, {len(entries & identical)} exact")
    print(f"Outside instruction regions: {len(app)-len(mapped)} bytes "
          f"({len(identical-mapped)} exact)")
    gaps = execution_gaps(matches["ranges"], mapped, visited)
    unvisited = mapped - visited
    require(sum(g["bytes"] for g in gaps) == len(unvisited), "Missing instruction count")
    require(sum(g["bytes"] for g in gaps if g["status"] == "exact") ==
            len(unvisited & identical), "Missing exact instruction count")
    print(f"Unvisited instruction bytes: {len(unvisited)} "
          f"({len(unvisited & identical)} exact, {len(unvisited - identical)} open)")
    pending = open_code(matches["ranges"], mapped, visited)
    factory = Machine(app=app)
    rebuilt = Machine(elf=output / "layout.elf")
    for row in pending:
        address = row["address"]
        symbol = row["section"].removeprefix(".text.")
        if row["provider"] == "c" and rebuilt.symbols.get(symbol) == address:
            original = direct_calls(factory.cpu, address, row["size"])
            linked = direct_calls(rebuilt.cpu, address, row["placed_bytes"])
            row["calls"] = compare_calls(original, linked)
            if row["size"] == row["placed_bytes"]:
                row["instructions"] = compare_instructions(factory.cpu, rebuilt.cpu, address,
                                                           row["size"])
    if pending:
        print("Largest open code ranges (bytes, including inline tables)")
        print(f"{'Section':32} {'Original':>8} {'Built':>8} {'Different':>10} {'Instruction bytes visited':>26}")
        for row in pending[:5]:
            diff = row["different_bytes"]
            trace = f"{row['visited']}/{row['instruction_bytes']}"
            print(f"{row['section']:32} {row['size']:8} {row['placed_bytes']:8} "
                  f"{diff if diff is not None else '-':>10} {trace:>26}")
    summary = dict(instructions=count, table_bytes=tables, instruction_bytes=len(mapped),
                   regions=areas, gaps=gaps, open_code=pending)
    (output / "regions.json").write_text(json.dumps(summary, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    report(reference(args.app), args.output)
