"""Ask JieLi ld to link each public experiment at its recorded address."""

import re
import subprocess
from collections import Counter
from pathlib import Path

from elftools.elf.elffile import ELFFile

FLASH = 0x1E000C0
BINDINGS = Path(__file__).with_name("pass262.map")


def bindings():
    values = {}
    for line in BINDINGS.read_text().splitlines():
        if line and not line.startswith("#"):
            name, address = line.split()
            if name in values:
                raise ValueError(f"Duplicate binding for {name}")
            values[name] = int(address, 0)
    return values


def imported(name, values):
    # Direct experiments encode some external addresses in the symbol itself.
    match = re.fullmatch(r"mem_([0-9a-f]+)|ext_([0-9a-f]+)_\d+", name)
    if match:
        return int(match[1] or match[2], 16)
    return values[name]


def function(elf, name):
    entries = elf.get_section_by_name(".symtab").get_symbol_by_name(name)
    if not entries or len(entries) != 1 or entries[0]["st_info"]["type"] != "STT_FUNC":
        raise ValueError(f"Expected one function named {name}")
    symbol = entries[0]
    return symbol, elf.get_section(symbol["st_shndx"])


def layout(obj, name, address, values):
    # Some direct experiments place neighbours and a shared tail in one
    # section. Keep the entire section in the ELF, measure only the symbol.
    with obj.open("rb") as stream:
        elf = ELFFile(stream)
        symbol, section = function(elf, name)
        start = address - symbol["st_value"]
        imports = {}
        local = {}
        types = Counter()
        relocs = elf.get_section_by_name(".rela" + section.name)
        if relocs:
            symbols = elf.get_section(relocs["sh_link"])
            for reloc in relocs.iter_relocations():
                target = symbols.get_symbol(reloc["r_info_sym"])
                if target["st_shndx"] != symbol["st_shndx"]:
                    value = imported(target.name, values)
                    if target["st_info"]["bind"] == "STB_LOCAL":
                        # Two local IRQ helpers live in RAM in the pass256 experiment.
                        part = elf.get_section(target["st_shndx"])
                        local[part.name] = value - target["st_value"]
                    else:
                        imports[target.name] = value
                offset = reloc["r_offset"] - symbol["st_value"]
                if 0 <= offset < symbol["st_size"]:
                    types[reloc["r_info_type"]] += 1

        if local:
            for entry in elf.get_section_by_name(".symtab").iter_symbols():
                if entry["st_shndx"] == "SHN_UNDEF" and entry.name:
                    imports[entry.name] = imported(entry.name, values)
        script = "".join(f"{key} = {value:#x};\n" for key, value in imports.items())
        script += "SECTIONS {\n"
        for part, addr in local.items():
            script += f"  {part} {addr:#x} : {{ *({part}) }}\n"
        script += f"  .text {start:#x} : {{ *({section.name}) }}\n"
        script += "  /DISCARD/ : { *(*) }\n}\n"
        return script, types


def compare(linker, obj, row, out, values):
    name = row["symbol"]
    address = FLASH + row["app_offset"]
    script, types = layout(obj, name, address, values)
    command = out / f"{name}.ld"
    command.write_text(script)
    result = out / f"{name}.elf"
    # As in the BR23 SDK, flash calls reach low RAM and mask ROM via
    # the instruction bus alias at 0x2000000. Absolute data addresses stay low.
    subprocess.run([linker, "--dont-complain-call-overflow", "-T", command,
                    "-o", result, obj], check=True)
    with result.open("rb") as stream:
        elf = ELFFile(stream)
        sym, section = function(elf, name)
        if sym["st_value"] != address or sym["st_size"] != row["body_bytes"]:
            raise ValueError(f"Wrong address or function size for {name}")
        begin = address - section["sh_addr"]
        return section.data()[begin:begin + sym["st_size"]], types


def replay(ledger, objects, linker, out, app):
    sources = {str(src): obj for src, obj, kind in objects if kind != "host"}
    out.mkdir(parents=True, exist_ok=True)
    values = bindings()
    kinds = Counter()
    relocs = Counter()
    count = 0
    for row in ledger["rows"]:
        if not row["source"]:
            continue
        obj = sources[row["source"]]
        code, types = compare(linker, obj, row, out, values)
        offset = row["app_offset"]
        if code != app[offset:offset + row["body_bytes"]]:
            raise ValueError(f"Linked code differs for {row['symbol']} at app+{offset:#x}")
        count += 1
        kinds[row["source"].split("/")[0]] += len(code)
        relocs.update(types)
    print(f"Exact isolated symbols: {count}, {sum(kinds.values())} bytes {dict(kinds)}")
    print(f"Relocations in those symbols: {dict(relocs)}")
