"""Check resolved PI32v2 references in a final executable, including calls across the PC wrap."""

import argparse
from collections import Counter
from pathlib import Path
import re
from struct import iter_unpack, unpack_from

from elftools.elf.constants import SH_FLAGS
from elftools.elf.elffile import ELFFile

# R_PI32V2 relocations in the BR23 toolchain.
LONG_JUMP_23M2, MOV_ABS32, ABS32 = 2, 5, 8
PC_MASK = (1 << 25) - 1


def destination(kind, pc, data, offset):
    """Read the target that the processor will actually use at this site."""
    if kind not in (LONG_JUMP_23M2, MOV_ABS32, ABS32):
        raise ValueError(f"Unsupported PI32v2 relocation {kind} at {pc:#x}")
    size = 6 if kind == MOV_ABS32 else 4
    if offset < 0 or offset + size > len(data):
        raise ValueError(f"Relocation outside its section at {pc:#x}")
    if kind == ABS32:
        return unpack_from("<I", data, offset)[0]
    opcode, = unpack_from("<H", data, offset)
    if kind == MOV_ABS32:
        if opcode & 0xfff0 not in (0xffc0, 0xffe0):
            raise ValueError(f"Expected a 32-bit immediate load at {pc:#x}")
        return unpack_from("<I", data, offset + 2)[0]

    # call.l and goto.l carry a signed displacement in halfwords from
    # the following instruction. Adding it can cross from flash into RAM.
    if opcode & 0xff80 != 0xea80:
        raise ValueError(f"Expected a long call or branch at {pc:#x}")
    low, = unpack_from("<H", data, offset + 2)
    distance = (opcode & 0x3f) << 16 | low
    if distance & (1 << 21):
        distance -= 1 << 22
    return (pc + 4 + 2 * distance) & PC_MASK


def verify_step(elf):
    """The local short tail branch has no external relocation record."""
    from pi32v2_emu.encoding import enc

    symbols = elf.get_section_by_name(".symtab")
    jump, = symbols.get_symbol_by_name("__track_release_jump")
    release, = symbols.get_symbol_by_name("track_release")
    section = elf.get_section(jump["st_shndx"])
    pc = jump["st_value"]
    offset = pc - section["sh_addr"]
    delta = release["st_value"] - (pc + 2)
    if (delta % 2 or not -2048 <= delta < 2048 or
            section.data()[offset:offset+2] != enc("goto.s", n=(delta // 2) & 0x7ff)):
        raise ValueError(f"Short branch at {pc:#x} does not reach track_release")


def usb_leaf(data):
    """Recognize straight-line USB register writes using only r0 and r1."""
    from pi32v2_emu.encoding import TABLE, enc

    if not data.endswith(enc("rts")) or len(data) % 2:
        return False
    words = "".join(f"{w:016b}" for w, in iter_unpack("<H", data[:-2]))
    # The R3 table supplies every opcode and operand width. Limit the register
    # fields of each allowed operation to the low pair. Immediates are free.
    patterns = []
    for name in ("li.u8", "li.u32", "add.modimm.rri.p", "st.w"):
        form = "".join(TABLE[name]["encoding"])
        for reg in "rdsb":
            if reg in form:
                form = form.replace(reg, "0", form.count(reg)-1)
        patterns.append(re.sub("[a-z]", "[01]", form))
    return bool(re.fullmatch("(?:" + "|".join(patterns) + ")+", words))


def verify_usb(elf):
    """The scheduled Bluetooth task keeps its state pointer in r2 over detach."""
    symbols = elf.get_section_by_name(".symtab")
    if not symbols.get_symbol_by_name("__bt_usb_preserves_r2"):
        return

    def body(name):
        symbol, = symbols.get_symbol_by_name(name)
        section = elf.get_section(symbol["st_shndx"])
        pc = symbol["st_value"]
        start = pc - section["sh_addr"]
        return pc, section.data()[start:start+symbol["st_size"]]

    pc, wrapper = body("board_disconnect_usb")
    target, leaf = body("usb_disable")
    # Only a direct long tail jump can transfer control to this leaf.
    if (len(wrapper) != 4 or unpack_from("<H", wrapper)[0] & 0xffc0 != 0xeac0 or
            destination(LONG_JUMP_23M2, pc, wrapper, 0) != target or not usb_leaf(leaf)):
        raise ValueError("USB detach may clobber r2. Rebuild with -B BT_USB_IPRA=0")


def verify(elf):
    counts = Counter()
    for records in elf.iter_sections():
        if records["sh_type"] not in ("SHT_RELA", "SHT_REL"):
            continue
        section = elf.get_section(records["sh_info"])
        if not section["sh_flags"] & SH_FLAGS.SHF_ALLOC:
            continue
        if not records.is_RELA():
            raise ValueError(f"Missing addends for {section.name}")
        data = section.data()
        symbols = elf.get_section(records["sh_link"])
        for record in records.iter_relocations():
            pc = record["r_offset"]
            kind = record["r_info_type"]
            symbol = symbols.get_symbol(record["r_info_sym"])
            target = symbol["st_value"] + record["r_addend"]
            actual = destination(kind, pc, data, pc - section["sh_addr"])
            if actual != target:
                raise ValueError(f"{section.name} at {pc:#x} refers to {actual:#x}, "
                                 f"expected {symbol.name} with addend at {target:#x}")
            counts[kind] += 1
    if not counts[LONG_JUMP_23M2]:
        raise ValueError("No linked calls found. Link with --emit-relocs")
    verify_step(elf)
    verify_usb(elf)
    return counts


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    args = parser.parse_args()
    with args.elf.open("rb") as stream:
        counts = verify(ELFFile(stream))
    print(f"{args.elf}: verified {counts[LONG_JUMP_23M2]} long calls and jumps, "
          f"{counts[MOV_ABS32]} immediate addresses and {counts[ABS32]} pointers")
