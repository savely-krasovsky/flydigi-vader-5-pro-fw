"""Find unique BR23 LTO function candidates. Never modify or link an object."""

import argparse
import hashlib
import json
import re
from bisect import bisect_left
from collections import defaultdict
from pathlib import Path

from elftools.elf.elffile import ELFFile

WORK = Path(__file__).resolve().parents[3] / "work/si"
SHA256 = "a567adda45609308eb4a190b43fc5af1f61669362ddbbd1b10dcc2b72cf9b62c"
BT_SECTIONS = (".bt_", ".ble_", ".classic_", ".hci_")
# The displacement of a long call or jump occupies 22 bits. MOV ABS32
# has a complete two-byte opcode and a four-byte absolute immediate.
OPERANDS = {2: b"\xc0\xff\x00\x00", 5: b"\xff\xff\x00\x00\x00\x00"}


def locate(app, body, relocations):
    """Return the sole aligned location matching the non-relocated bits."""
    mask = bytearray([255]) * len(body)
    previous = 0
    for pos, kind in relocations:
        bits = OPERANDS.get(kind)
        if bits is None or pos < previous or pos + len(bits) > len(body) or pos % 2:
            return None
        previous = pos + len(bits)
        mask[pos:previous] = bits
    if mask.count(255) < 10:
        return None
    spans = [m.span() for m in re.finditer(b"\xff{6,}", mask)]
    if not spans:
        return None
    first, end = max(spans, key=lambda span: span[1] - span[0])
    anchor = body[first:end]
    found = None
    start = first
    while (at := app.find(anchor, start)) >= 0:
        start = at + 1
        offset = at - first
        if offset % 2 or offset + len(body) > len(app):
            continue
        if all((app[offset+i] ^ byte) & mask[i] == 0 for i, byte in enumerate(body)):
            if found is not None:
                return None
            found = offset
    return found


def candidates(elf, app):
    if elf["e_type"] != "ET_REL" or elf.elfclass != 32 or not elf.little_endian:
        raise ValueError("Expected the SDK's relocatable ELF32 LTO output")
    sections = {}
    relocations = defaultdict(list)
    for i, section in enumerate(elf.iter_sections()):
        if section["sh_flags"] & 6 == 6:
            sections[i] = (section.name, section.data())
        if section["sh_type"] == "SHT_RELA" and not section.name.startswith(".rela.debug"):
            entries = relocations[section["sh_info"]]
            entries.extend((r["r_offset"], r["r_info_type"]) for r in section.iter_relocations())
            entries.sort()
    for symbol in elf.get_section_by_name(".symtab").iter_symbols():
        section = symbol["st_shndx"]
        if section not in sections or symbol["st_info"]["type"] != "STT_FUNC":
            continue
        name, data = sections[section]
        start = symbol["st_value"]
        end = start + symbol["st_size"]
        if end > len(data):
            raise ValueError(f"Invalid extent for {symbol.name}")
        rel = relocations[section]
        fields = [(pos-start, kind)
                  for pos, kind in rel[bisect_left(rel, (start,)):bisect_left(rel, (end,))]]
        offset = locate(app, data[start:end], fields)
        if offset is not None:
            yield dict(name=symbol.name, section=name, size=end-start, input_offset=start,
                       app_offset=offset, relocations=len(fields))


def extent(rows):
    offsets = set()
    for row in rows:
        start = row["app_offset"]
        offsets.update(range(start, start + row["size"]))
    return len(offsets)


def compare(folder, app):
    with (folder / "sdk.elf.o").open("rb") as src:
        rows = sorted(candidates(ELFFile(src), app), key=lambda r: r["app_offset"])
    summary = dict(functions=len(rows), candidate_bytes=extent(rows),
                   no_relocations=extent(r for r in rows if not r["relocations"]),
                   bluetooth=extent(r for r in rows if r["section"].startswith(BT_SECTIONS)))
    report = dict(build=json.loads((folder / "build.json").read_text()), summary=summary, rows=rows)
    (folder / "candidates.json").write_text(json.dumps(report, indent=2) + "\n")
    print(f"{folder.name:7} {len(rows):4} {summary['no_relocations']:7} "
          f"{summary['bluetooth']:7} {summary['candidate_bytes']:7} "
          f"{summary['candidate_bytes']/len(app):7.2%}", flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ref", type=Path, default=WORK / "app.bin")
    parser.add_argument("--builds", type=Path, default=WORK / "sdk")
    args = parser.parse_args()
    application = args.ref.read_bytes()
    if hashlib.sha256(application).hexdigest() != SHA256:
        parser.error("Expected the SI 3.6.0.5 application")
    manifests = sorted(args.builds.glob("*/build.json"))
    if not manifests:
        parser.error("No SDK builds found")
    print("Version Fns   NoRel      BT   Total   Share")
    for manifest in manifests:
        compare(manifest.parent, application)
