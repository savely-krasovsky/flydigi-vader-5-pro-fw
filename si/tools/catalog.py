"""Order native and LTO constants by their declarations in the two C catalogs."""

import re
import sys
from pathlib import Path

from elftools.elf.elffile import ELFFile


def members(records, name):
    # Clang indents embedded records further. Only immediate members
    # describe linker inputs, including the spi_mux function pointer array.
    fields = []
    for row in records.partition(f"| {name}\n")[2].splitlines():
        if "| [sizeof=" in row:
            if fields and len(set(fields)) == len(fields):
                return fields
            break
        if re.match(r"^ *\d+ \|     ", row):
            continue
        match = re.fullmatch(r" *\d+ \|   \S.* (\w+)", row)
        if not match:
            break
        fields.append(match[1])
    raise ValueError(f"Invalid {name} record layout")


def render(records, objects):
    firmware = members(records, "FirmwareCatalog")
    if firmware.pop() != "reports":
        raise ValueError("ReportCatalog must end FirmwareCatalog")
    reports = members(records, "ReportCatalog")

    # Naming native files also establishes the order of their code in ld.
    # Only constants defined in the merged LTO object need a wildcard.
    owners = {}
    sections = {".rodata." + field for field in firmware + reports}
    if len(sections) != len(firmware) + len(reports):
        raise ValueError("The two catalogs cannot claim the same input section")
    for obj in objects:
        with obj.open("rb") as stream:
            for section in ELFFile(stream).iter_sections():
                if section.name not in sections:
                    continue
                if section.name in owners:
                    raise ValueError(f"Ambiguous catalog input {section.name}")
                owners[section.name] = f'"{obj}"'

    def selectors(fields):
        names = (".rodata." + field for field in fields)
        return "\n".join(f"    {owners.get(name, '*')}({name})" for name in names)

    return f"{selectors(firmware)}\n    report_catalog = .;\n{selectors(reports)}"


if __name__ == "__main__":
    records, *objects = map(Path, sys.argv[1:])
    print(render(records.read_text(), objects))
