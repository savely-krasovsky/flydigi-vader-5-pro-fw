"""Flatten a self-contained BR23 ELF by load address for offline execution."""

import argparse
import hashlib
from pathlib import Path

from elftools.elf.elffile import ELFFile


def assemble(segments, flash, ram_load, ram_size):
    """The loader copies the RAM prefix, including uninitialized zero regions."""
    limit = ram_load + ram_size
    if not 0 < ram_size < flash < ram_load < limit <= 0x2000000:
        raise ValueError("Bad BR23 memory geometry")
    image = bytearray(limit - flash)
    last = flash
    ordered = sorted(segments)
    if not ordered or ordered[0][0] != flash:
        raise ValueError("Missing reset segment")
    for load, address, data in ordered:
        if not data:
            raise ValueError("Empty load segment")
        end = load + len(data)
        if load < last:
            raise ValueError(f"Overlapping load at {load:#x}")
        if load < ram_load:
            if address != load or end > ram_load:
                raise ValueError(f"Bad flash segment at {address:#x}")
        elif load != ram_load + address or end > limit:
            raise ValueError(f"Bad RAM segment at {address:#x}")
        image[load-flash:end-flash] = data
        last = end
    if last != limit:
        raise ValueError("Missing end of RAM image")
    return bytes(image)


def build(path):
    with path.open("rb") as stream:
        elf = ELFFile(stream)
        entries = [s for s in elf.get_section_by_name(".symtab").iter_symbols() if s.name]
        symbols = {s.name: s for s in entries}
        flash = symbols["__flash_start"]["st_value"]
        ram = symbols["__ram_load"]["st_value"]
        size = symbols["__ram_size"]["st_value"]
        if elf.header["e_entry"] != flash or symbols["si_reset"]["st_value"] != flash:
            raise ValueError("Reset must be first")
        for symbol in entries:
            name = symbol.name
            index = symbol["st_shndx"]
            if index == "SHN_UNDEF":
                raise ValueError(f"Unresolved symbol {name}")
            if index == "SHN_ABS" and flash <= symbol["st_value"] < ram and name != "__flash_start":
                raise ValueError(f"Absolute application import {name}")
        segments = [(s["p_paddr"], s["p_vaddr"], s.data())
                    for s in elf.iter_segments(type="PT_LOAD") if s["p_filesz"]]
        return assemble(segments, flash, ram, size)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    image = build(args.elf)
    args.output.write_bytes(image)
    print(f"{args.output}  {len(image)} bytes  sha256 {hashlib.sha256(image).hexdigest()}")
