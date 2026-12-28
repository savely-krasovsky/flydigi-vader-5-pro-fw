"""Survey factory instruction bytes independently of matches and test coverage."""

import argparse
import hashlib
import json
import struct
from collections import Counter
from functools import cache
from pathlib import Path

from elftools.elf.elffile import ELFFile
from pi32v2_emu.encoding import TABLE

from diff_reset import copied_zeros
from factory_code import branch_target, coverage_by_area, instructions, survey
from machine import DATA, FLASH, Machine, reference, require
from trace_slots import byte_ranges, parallel_slots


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


def file_inventory(app, rows, code, tables, copied, *, guard=frozenset(), private=frozenset()):
    """Partition the original file independently of any execution trace."""
    claimed, exact = set(), set()
    for row in rows:
        start = row["offset"]
        end = start + row["size"]
        require(0 <= start < end <= len(app), "Comparison range outside application")
        span = range(start, end)
        require(claimed.isdisjoint(span), "Overlapping comparison ranges")
        claimed.update(span)
        if row["status"] == "exact":
            exact.update(span)

    offsets = set(range(len(app)))
    require(code <= offsets and copied <= offsets, "Map outside application")
    require(code.isdisjoint(tables) and tables <= claimed, "Invalid inline table mapping")
    require(copied.isdisjoint(claimed | code) and not any(app[i] for i in copied),
            "Expected zero-filled RAM objects outside comparison ranges")
    parts = {
        "function_code": code & claimed,
        "inline_tables": tables,
        "data": claimed - code - tables,
        "copied_zeros": copied,
        "unassigned_code": code - claimed,
        "unassigned_data": offsets - claimed - code - copied,
    }
    require(sum(map(len, parts.values())) == len(app), "Incomplete file inventory")

    def details(span):
        return dict(nonzero=sum(app[i] != 0 for i in span), ranges=byte_ranges(span))

    result = {}
    for name, offsets in parts.items():
        counts = dict(bytes=len(offsets), exact=len(offsets & exact))
        if name.startswith("unassigned_") or name == "copied_zeros":
            counts.update(details(offsets))
        result[name] = counts

    remaining = parts["unassigned_data"]
    known = guard | private
    require(guard.isdisjoint(private) and known <= remaining and not any(app[i] for i in known),
            "Expected disjoint zero-filled RAM guard and private window")
    spans = dict(data_guard=guard, private_window=private, other=remaining - known)
    result["unassigned_data"]["parts"] = {
        name: dict(bytes=len(span), **details(span)) for name, span in spans.items()
    }
    return result


def reset_ranges(elf):
    """Project the reset objects and the application link's private window onto the file."""
    with elf.open("rb") as stream:
        image = ELFFile(stream)
        base = DATA - FLASH
        copied = {base + i for _, start, size in copied_zeros(image)
                  for i in range(start, start + size)}

        def span(name):
            section = image.get_section_by_name(name)
            require(section is not None and section["sh_type"] == "SHT_PROGBITS",
                    f"Missing initialized data section {name}")
            start = base + section["sh_addr"]
            return range(start, start + section["sh_size"])

        begin = span(".data.allocator").stop
        end = span(".data.clock_limits").start
        require(begin <= end, "Allocator overlaps clock limits")
        return dict(copied=copied, guard=set(span(".data_magic")), private=set(range(begin, end)))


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


def code_range_coverage(rows, instructions, visited):
    """A code range can contain multiple functions. Exclude data and table-only spans."""
    total = complete = 0
    missed = []
    for row in rows:
        start = row["offset"]
        code = instructions.intersection(range(start, start + row["size"]))
        if not code:
            continue
        total += 1
        if code.isdisjoint(visited):
            missed.append(row["section"])
        elif code <= visited:
            complete += 1
    return dict(total=total, reached=total - len(missed), complete=complete, missed=missed)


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


def trace_offsets(execution, mapped):
    visited = {i for start, end in execution["ranges"] for i in range(start, end)}
    require(len(visited) == execution["instruction_bytes"] and visited <= mapped, "Execution map")
    paired = {i for start, end in execution["parallel_ranges"] for i in range(start, end)}
    require(paired <= visited and len(paired) == execution["parallel_bytes"] and
            len(visited - paired) == execution["pc_bytes"], "Parallel slot accounting")
    return visited, paired


def verify_trace(execution, rows, areas, cpu):
    """Check all code ranges, including a second pass without the isolated peer queue."""
    mapped = set().union(*areas.values())
    visited, paired = trace_offsets(execution, mapped)
    if execution["elf"] == "application.elf":
        require(execution["mapped_bytes"] == len(mapped) and
                execution["areas"] == coverage_by_area(areas, visited, paired),
                "Inconsistent standalone instruction map")
    require(parallel_slots(cpu, visited - paired) == paired, "Incorrect parallel slot addresses")
    queue = execution["isolated_tws_queue"]
    extra = {i for start, end in queue["ranges"] for i in range(start, end)}
    require(extra <= visited and len(extra) == queue["additional_bytes"] and
            len(visited - extra) == queue["instruction_bytes_without_queue"], "TWS queue accounting")
    counts = {}
    for scope, offsets in (("all", visited), ("without_tws_queue", visited - extra)):
        coverage = code_range_coverage(rows, mapped, offsets)
        missed = coverage["missed"]
        label = f"{execution['elf']} {scope}"
        require(coverage["total"] and not missed, f"{label} missed code ranges {missed}")
        print(f"{label}: {coverage['reached']}/{coverage['total']} code ranges, "
              f"{len(offsets)}/{len(mapped)} instruction bytes")
        counts[scope] = coverage
    return counts


def verify_reports(app, output, areas, matches, execution):
    """Bind both differential runs to the same reference and current build products."""
    from diff import GAMEPAD_STAGES, TWS_QUEUE_TESTS, comparisons_for, group_name
    from tools.image import build
    from tools.layout import ranges

    reference_sha = hashlib.sha256(app).hexdigest()
    flat = matches["flat_image"]
    require(flat["sha256"] == reference_sha and flat["equal_bytes"] == len(app) and
            flat["different_bytes"] == 0, "Inconsistent factory image comparison")
    rows = matches["ranges"]
    require(matches["counts"]["exact"] == len(rows), "Inconsistent exact range count")
    for span, row in zip(ranges(True), rows, strict=True):
        require((row["section"], row["address"], row["offset"], row["size"]) ==
                (span.section, span.start, span.offset, span.size) and row["status"] == "exact" and
                row["placed_bytes"] == span.size and row["different_bytes"] == 0,
                f"Layout mismatch for {span.section}")
    standalone = json.loads((output / "application-execution.json").read_text())
    stages = {group_name(test) for test in GAMEPAD_STAGES}
    expected = {group_name(test) for test in comparisons_for(sdk=True, standalone=False)}
    require(execution["groups"].keys() == expected, "Missing or unexpected comparison groups")
    shared = {k: v for k, v in execution["groups"].items() if k not in stages}
    require(shared == standalone["groups"] and standalone["gamepad_stage_cases"] == 0 and
            execution["gamepad_stage_cases"] == sum(execution["groups"][k] for k in stages),
            "Standalone and component test groups disagree")
    queued = {group_name(test): shared[group_name(test)] for test in TWS_QUEUE_TESTS}

    def digest(name):
        return hashlib.sha256((output / name).read_bytes()).hexdigest()

    require(execution["component"] == "component.elf" and
            execution["component_sha256"] == digest("component.elf"), "Stale component trace")
    cpu = Machine(app=app).cpu
    result = {}
    for name, trace in (("layout", execution), ("application", standalone)):
        elf = name + ".elf"
        require(trace["elf"] == elf and trace["elf_sha256"] == digest(elf) and
                trace["reference_sha256"] == reference_sha, f"Stale trace for {elf}")
        require(trace["ordered_ram"] is True and trace["cases"] == sum(trace["groups"].values()),
                f"Incomplete differential run for {elf}")
        queue = trace["isolated_tws_queue"]
        require(queue["groups"] == queued and queue["cases"] == sum(queued.values()),
                f"Isolated TWS comparisons disagree for {elf}")
        image = (output / (name + ".bin")).read_bytes()
        require(build(output / elf) == image, f"Stale binary for {elf}")
        if name == "layout":
            require(image == app, "Layout binary differs from the factory application")
        result[name] = verify_trace(trace, rows, areas, cpu)
    return result


def report(app, output, *, verify=False):
    destination = output / "regions.json"
    destination.unlink(missing_ok=True)
    regions, count, tables = survey(app)
    mapped = set().union(*regions.values())
    matches = json.loads((output / "matches.json").read_text())
    execution = json.loads((output / "execution.json").read_text())
    visited, paired = trace_offsets(execution, mapped)
    identical = set()
    for row in matches["ranges"]:
        if row["status"] == "exact":
            identical.update(range(row["offset"], row["offset"] + row["size"]))
    providers = implementation_map(matches["ranges"], mapped)
    inventory = file_inventory(app, matches["ranges"], mapped, tables,
                               **reset_ranges(output / "layout.elf"))
    require(sum(item["exact"] for item in inventory.values()) == matches["exact_bytes"],
            "File inventory and exact totals disagree")
    native = providers["c"]
    areas = {}
    print(f"{count} instructions, {len(mapped)} bytes, {len(tables)} inline table bytes")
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
    print("File inventory (disjoint bytes)")
    for name, item in inventory.items():
        extra = f", {item['nonzero']} nonzero" if "nonzero" in item else ""
        print(f"{name:26} {item['bytes']:7} bytes, {item['exact']:6} exact{extra}")
    coverage = code_range_coverage(matches["ranges"], mapped, visited)
    print(f"Code ranges reached: {coverage['reached']}/{coverage['total']}, "
          f"{coverage['complete']} with all instruction bytes visited")
    gaps = execution_gaps(matches["ranges"], mapped, visited)
    unvisited = mapped - visited
    require(sum(g["bytes"] for g in gaps) == len(unvisited), "Missing instruction count")
    require(sum(g["bytes"] for g in gaps if g["status"] == "exact") ==
            len(unvisited & identical), "Missing exact instruction count")
    print(f"Unvisited instruction bytes: {len(unvisited)} "
          f"({len(unvisited & identical)} in exact ranges, {len(unvisited - identical)} outside)")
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
    summary = dict(instructions=count, table_bytes=len(tables), instruction_bytes=len(mapped),
                   regions=areas, gaps=gaps, open_code=pending, file_inventory=inventory,
                   code_range_coverage=coverage)
    if verify:
        summary["verified_traces"] = verify_reports(app, output, regions, matches, execution)
    destination.write_text(json.dumps(summary, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--verify", action="store_true",
                        help="check the current binaries and both ordered execution reports")
    args = parser.parse_args()
    report(reference(args.app), args.output, verify=args.verify)
