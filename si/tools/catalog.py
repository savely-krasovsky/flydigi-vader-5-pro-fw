"""Order native and LTO constants by their declarations in the two C catalogs."""

import re
import sys
from pathlib import Path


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


def render(records):
    firmware = members(records, "FirmwareCatalog")
    if firmware.pop() != "reports":
        raise ValueError("ReportCatalog must end FirmwareCatalog")
    reports = members(records, "ReportCatalog")

    fields = firmware + reports
    if len(set(fields)) != len(fields):
        raise ValueError("The two catalogs cannot claim the same input section")

    def selectors(fields):
        return "\n".join(f"    *(.rodata.{field})" for field in fields)

    return f"{selectors(firmware)}\n    report_catalog = .;\n{selectors(reports)}"


if __name__ == "__main__":
    print(render(Path(sys.argv[1]).read_text()))
