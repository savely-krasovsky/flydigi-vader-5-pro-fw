"""Verify whole ELF symbols and segments against the factory application."""

import argparse
import hashlib
import json
import re
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

from elftools.elf.constants import SH_FLAGS
from elftools.elf.elffile import ELFFile

if __package__:
    from .image import build as build_image
else:
    from image import build as build_image

FLASH = 0x1E000C0
DATA = 0x1E2F288
END = 0x1E3541C
APPLICATION_SHA = "a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c"
LAYOUT = Path(__file__).resolve().parents[1] / "tests/factory/layout.map"
RUNTIME = {".runtime.text.libc", ".runtime.text.compiler_rt"}


@dataclass(frozen=True)
class Range:
    start: int
    end: int
    section: str
    expected: str
    sdk: bool = False

    @property
    def size(self):
        return self.end - self.start

    @property
    def offset(self):
        if FLASH <= self.start < self.end <= DATA:
            return self.start - FLASH
        if 0 <= self.start < self.end <= END - DATA:
            return self.start + DATA - FLASH
        raise ValueError(f"Invalid range {self}")


def source_ranges(path=LAYOUT, sdk=False):
    seen = set()
    last = 0
    for row in path.read_text().splitlines():
        if not row or row.startswith("#"):
            continue
        start, end, section, expected = row.split()
        item = Range(int(start, 0), int(end, 0), section, expected, sdk)
        if (item.start < last or section in seen or expected not in ("open", "exact")
                or not (section in RUNTIME or re.fullmatch(r"\.(text|rodata|data|sdk)\.[.a-zA-Z0-9_]+", section))):
            raise ValueError(f"Overlapping, unsorted or invalid layout at {item}")
        if item.offset + item.size > END - FLASH:
            raise ValueError(f"Out of bounds {item}")
        last = item.end
        seen.add(section)
        yield item


def ranges(sdk=False):
    entries = list(source_ranges())
    if sdk:
        entries.extend(source_ranges(LAYOUT.with_name("sdk.map"), True))
    previous = 0
    seen = set()
    for entry in sorted(entries, key=lambda item: item.start):
        if entry.start < previous or entry.section in seen:
            raise ValueError(f"Overlapping or duplicate range {entry}")
        previous = entry.end
        seen.add(entry.section)
        yield entry


def local_section(path, section):
    """Disambiguate out-of-line copies of the same static header function."""
    source = Path(path)
    return f".text.{source.parent.name}.{source.stem}.{section.removeprefix('.text.')}"


def provider(item, functions, linked_section):
    """Identify the code actually linked, independently of its final address."""
    if item.section in RUNTIME:
        return "runtime" if linked_section else None
    if item.section.startswith(".sdk.text."):
        return "sdk" if linked_section else None
    if not item.section.startswith(".text.") or item.section not in functions:
        return None
    if item.sdk:
        return "sdk"
    if item.section in (".text.si_reset", ".text.rom_restart", ".text.fault_entry",
                        ".text.context_irq", ".text.context_start", ".text.mmu_move",
                        ".text.stack_switch", ".text.interrupt_lock", ".text.interrupt_unlock",
                        ".text.clock_target"):
        return "assembly"
    return "c"


def compare_body(placed, actual, original):
    """Byte positions are comparable only for complete bodies at the original address."""
    if not placed:
        return "unplaced", None
    if len(actual) != len(original):
        return "size", None
    if actual != original:
        return "bytes", sum(a != b for a, b in zip(actual, original))
    return "exact", 0


def compare_image(actual, original, ram_offset, spans=None):
    """Count fixed file positions, including gaps outside the symbol map."""
    if len(actual) != len(original) or not 0 < ram_offset < len(original):
        raise ValueError("Unexpected application geometry")
    changed = bytearray(a != b for a, b in zip(actual, original))
    differences = sum(changed)
    result = dict(equal_bytes=len(original) - differences, different_bytes=differences,
                  ram_bytes=len(original) - ram_offset, ram_different_bytes=sum(changed[ram_offset:]))
    if spans is not None:
        # Compare full factory spans even if a shorter body leaves a tail
        # for padding or another function. Keep symbol comparisons separate.
        sections = Counter()
        end = 0
        for item in sorted(spans, key=lambda item: item.offset):
            start = item.offset
            if start < end or item.size <= 0 or start + item.size > len(changed):
                raise ValueError(f"Invalid factory span {item}")
            end = start + item.size
            count = sum(changed[start:end])
            if count:
                sections[item.section] += count
                changed[start:end] = bytes(item.size)
        gaps = [match.span() for match in re.finditer(b"\x01+", changed)]
        result.update(differences_by_section=sections, differences_outside_sections=gaps)
    return result


def image_regressions(flat):
    """Require a byte-identical SDK image, including fill and reset storage."""
    yield from flat["differences_by_section"]
    if flat["ram_different_bytes"]:
        yield "RAM load image"
    for start, end in flat["differences_outside_sections"]:
        yield f"file gap [{start:#x}, {end:#x})"


# These ranges describe complete archives, SDK sections, merged strings or
# registries. All other ranges must have their own sized ELF symbol, even
# when the linker combines hundreds of them into a single output section.
GROUPS = {
    *RUNTIME, ".sdk.data.auth", ".sdk.data.hash", ".sdk.data.hash_name",
    ".sdk.data.ssp", ".sdk.text.hash", ".sdk.text.pairing",
    ".data.allocator", ".data.applications", ".data.voice_state", ".rodata.classic_names",
    ".rodata.no_fields", ".rodata.file_systems", ".rodata.stores", ".rodata.tws_channels",
    ".rodata.event_hooks", ".rodata.clock_clients", ".rodata.lib_version",
    ".rodata.devices", ".rodata.targets", ".rodata.system_services", ".rodata.storage_services",
}


def linked_bodies(elf, spans):
    """Measure linked bodies independently of their expected positions and sizes."""
    wanted = {item.section for item in spans}
    bodies = {}
    sections = {}
    source = None
    for symbol in elf.get_section_by_name(".symtab").iter_symbols():
        kind = symbol["st_info"]["type"]
        if kind == "STT_FILE":
            source = symbol.name
        index = symbol["st_shndx"]
        # ROM aliases may retain STT_FUNC and the archive symbol size.
        if (kind not in ("STT_FUNC", "STT_OBJECT") or not symbol["st_size"]
                or not isinstance(index, int)):
            continue
        if index not in sections:
            section = elf.get_section(index)
            if section["sh_type"] != "SHT_PROGBITS" or not section["sh_flags"] & SH_FLAGS.SHF_ALLOC:
                continue
            sections[index] = section["sh_addr"], section["sh_flags"], section.data()
        base, flags, data = sections[index]
        if kind == "STT_FUNC":
            if not flags & SH_FLAGS.SHF_EXECINSTR:
                continue
            name = ".text." + symbol.name
            if source and symbol["st_info"]["bind"] == "STB_LOCAL":
                local = local_section(source, name)
                if local in wanted:
                    name = local
        else:
            name = (".data." if flags & SH_FLAGS.SHF_WRITE else ".rodata.") + symbol.name
        if name not in wanted or name in GROUPS:
            continue
        start = symbol["st_value"]
        pos = start - base
        end = pos + symbol["st_size"]
        if pos < 0 or end > len(data) or name in bodies:
            raise ValueError(f"Invalid or ambiguous symbol {name}")
        bodies[name] = start, data[pos:end]
    for name in wanted & GROUPS:
        section = elf.get_section_by_name(name)
        if section and section["sh_type"] == "SHT_PROGBITS" and section["sh_flags"] & SH_FLAGS.SHF_ALLOC:
            bodies[name] = section["sh_addr"], section.data()
    return bodies


def check(linked, reference, report, verbose, sdk=False):
    app = reference.read_bytes()
    if len(app) != END - FLASH or hashlib.sha256(app).hexdigest() != APPLICATION_SHA:
        raise ValueError("Wrong factory application")
    spans = tuple(ranges(sdk))
    results, failed = [], []
    totals = Counter()
    with linked.open("rb") as f:
        bodies = linked_bodies(ELFFile(f), spans)
    for item in spans:
        code = item.section in RUNTIME or item.section.startswith((".text.", ".sdk.text."))
        address, actual = bodies.get(item.section, (None, b""))
        original = app[item.offset:item.offset + item.size]
        status, different = compare_body(address == item.start, actual, original)
        if status == "exact":
            category = "code" if code else "data"
            totals[category] += item.size
            if item.section in RUNTIME:
                totals["runtime_code"] += item.size
            if item.sdk:
                totals["sdk_" + category] += item.size
        if item.expected == "exact" and status != "exact":
            failed.append(item.section)
        if verbose:
            print(f"{item.start:07x} {item.section:40} {status:9} {len(actual):5}/{item.size}")
        results.append(dict(section=item.section, address=item.start, offset=item.offset,
                            size=item.size, status=status, placed_bytes=len(actual),
                            different_bytes=different,
                            provider=provider(item, bodies, bool(actual))))
        totals[status] += 1
    size = len(app)
    exact = totals["code"] + totals["data"]
    summary = dict(application_bytes=size, exact_bytes=exact, counts=totals, ranges=results)
    if sdk:
        image = build_image(linked)
        flat = compare_image(image, app, DATA - FLASH, spans)
        flat["sha256"] = hashlib.sha256(image).hexdigest()
        summary["flat_image"] = flat
        failed.extend(image_regressions(flat))
    report.write_text(json.dumps(summary, indent=2) + "\n")
    print(f"SI layout link: {totals['exact']}/{len(results)} exact ranges, "
          f"covering {exact} bytes ({exact / size:.2%} of the file)")
    print(f"Exact code: {totals['code']} bytes ({totals['code'] / size:.2%} of application), "
          f"exact data: {totals['data']} bytes ({totals['data'] / size:.2%})")
    print(f"Toolchain runtime subset: {totals['runtime_code']} code bytes")
    if sdk:
        print(f"SDK subset: {totals['sdk_code']} code and {totals['sdk_data']} data bytes")
        print(f"Flat image: {flat['equal_bytes']}/{size} equal byte positions "
              f"({flat['equal_bytes'] / size:.2%}), {flat['different_bytes']} different "
              f"({flat['ram_different_bytes']} in {flat['ram_bytes']} RAM load bytes)")
    print(f"Unmatched layout entries: {totals['size']} size, {totals['bytes']} content, "
          f"{totals['unplaced']} unplaced. See {report}")
    if failed:
        raise SystemExit("Regressed ranges: " + ", ".join(dict.fromkeys(failed)))

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=["check"])
    parser.add_argument("--sdk", action="store_true")
    parser.add_argument("linked", type=Path)
    parser.add_argument("reference", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("-v", "--verbose", action="store_true")
    args = parser.parse_args()
    check(args.linked, args.reference, args.report, args.verbose, args.sdk)
