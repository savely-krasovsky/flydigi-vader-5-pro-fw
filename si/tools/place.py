"""Place complete linker inputs in the gaps between recovered addresses."""

import re
from dataclasses import dataclass
from pathlib import Path

from elftools.elf.elffile import ELFFile


@dataclass(frozen=True)
class Input:
    selector: str
    size: int
    alignment: int
    section: str = ""
    target: int | None = None
    capacity: int = 0


def gaps(sections, start, end):
    for address, size in sorted(sections):
        if not size:
            continue
        if address < start or address + size > end:
            raise ValueError(f"Invalid or overlapping section at {address:#x}")
        if address > start:
            yield start, address
        start = address + size
    if start < end:
        yield start, end


def reserve(free, address, size):
    for i, (start, end) in enumerate(free):
        if start <= address and address + size <= end:
            free[i:i+1] = list(gaps([(address, size)], start, end))
            return True
    return False


def place(free, inputs):
    """Prefer original starts, then use best fit in decreasing size order."""
    pending = []
    # Keep entries that fit their original span ahead of larger neighbours.
    # LTO code first becomes measurable in the probe, after native objects.
    for item in sorted(inputs, key=lambda item: (item.size > item.capacity, -item.size)):
        target = item.target
        if target is not None and target % item.alignment == 0 and reserve(free, target, item.size):
            yield target, item
        else:
            pending.append(item)
    for item in sorted(pending, key=lambda item: -item.size):
        choices = []
        for start, end in free:
            address = (start + item.alignment - 1) & -item.alignment
            if address + item.size <= end:
                choices.append((end - start, address))
        if not choices:
            raise ValueError(f"No room for {item.selector} ({item.size} bytes)")
        _, address = min(choices)
        reserve(free, address, item.size)
        yield address, item


def members(link_map, section):
    """Read input ownership after LTO and garbage collection from the JieLi ld map."""
    group = section.name
    body = link_map.split("\n" + group + " ", 1)[1].split("\n.", 1)[0]
    # ld wraps the address and file onto the next line after long names.
    row = r"^ (\.[\w.]+|\*fill\*)\s+(0x[\da-f]+)\s+(0x[\da-f]+) +([^\n]*)"
    cursor = section["sh_addr"]
    for match in re.finditer(row, body, re.MULTILINE):
        name, address, size, path = match.groups()
        if cursor != int(address, 16):
            raise ValueError(f"Missing input at {cursor:#x} in {group}")
        length = int(size, 16)
        cursor += length
        if length and name != "*fill*":
            yield name, length, path
    if cursor != section["sh_addr"] + section["sh_size"]:
        raise ValueError(f"Incomplete input list for {group}")


def plan(probe, output, slots, flash, data):
    """Use only section metadata. The second link reads the original objects."""
    script, marker, _ = probe.with_suffix(".ld").read_text().partition("  /* Measure remaining inputs */")
    if not marker:
        raise ValueError("Missing measurement sections")
    lines = [script]
    link_map = probe.with_suffix(".map").read_text()
    first_data = slots[".data.idle_name"].start
    ram, rom = [], []
    alignments = {}
    with probe.open("rb") as stream:
        elf = ELFFile(stream)
        for group in (".ram_code", ".unplaced"):
            section = elf.get_section_by_name(group)
            if not section:
                continue
            for name, size, path in members(link_map, section):
                if path not in alignments:
                    with Path(path).open("rb") as obj:
                        alignments[path] = {s.name: s["sh_addralign"] for s in ELFFile(obj).iter_sections()}
                obj = "*.lto.o" if path.endswith(".lto.o") else f'"{path}"'
                slot = slots.get(name)
                target = slot.start if slot else None
                item = Input(f"{obj}({name})", size, alignments[path][name], name, target, slot.size if slot else 0)
                if group == ".ram_code" or (slot and slot.start < first_data):
                    ram.append(item)
                else:
                    rom.append(item)

        # Keep the linker's merged strings and constant pools together.
        pool = elf.get_section_by_name(".constants")
        if pool:
            rom.append(Input("*(.rodata .rodata.* .uECC_const)", pool["sh_size"], pool["sh_addralign"]))
        used = [(s["sh_addr"], s["sh_size"]) for s in elf.iter_sections() if s["sh_flags"] & 2]
        # Without the SDK, some controller calls resolve to absolute
        # service addresses. Keep the emulator's entry points outside
        # every relocated body, including the middle of a long instruction.
        imports = {s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()
                   if s["st_shndx"] == "SHN_ABS" and flash <= s["st_value"] < data
                   and s.name != "__flash_start"}
        used.extend((address, 2) for address in imports)
    for low, high, inputs in ((0x40, first_data, ram), (flash, data, rom)):
        free = list(gaps(((a, n) for a, n in used if low <= a < high), low, high))
        for address, item in sorted(place(free, inputs)):
            name = f".relocated.{address:x}"
            if address == item.target:
                name = item.section
            load = f"__ram_load + {address:#x}" if low < flash else f"{address:#x}"
            lines.append(f"  {name} {address:#x} : AT({load}) {{ {item.selector} }}")
    lines.extend(["  .overflow : { *(.text .text.* .uECC_code .data .data.* .bss .bss.* COMMON) }",
                  '  ASSERT(SIZEOF(.overflow) == 0, "Unplaced application section")', "}"])
    output.write_text("\n".join(lines) + "\n")
