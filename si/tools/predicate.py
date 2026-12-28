"""Predicate a short register-only PI32v2 block before assembly."""

import re
import sys
from struct import iter_unpack

from elftools.elf.elffile import ELFFile
from pi32v2_emu.encoding import enc


def instruction(name, text, **fields):
    # The R3 assembler defaults to the rotated-immediate form of "if"
    # even when the compiler would use the signed 12-bit comparison.
    words = iter_unpack("<H", enc(name, **fields))
    return "\t.short " + ", ".join(hex(word) for word, in words) + " ; " + text + "\n"


def assemble_line(line):
    # These mnemonics do not round-trip through the R3 assembly parser.
    # Preserve its DWARF register numbers and the two-address adds.
    text = line.strip()
    frame = re.fullmatch(r"\.cfi_offset (rets|r\d+), (-?\d+)", text)
    if frame:
        reg = 17 if frame[1] == "rets" else int(frame[1][1:])
        return f"\t.cfi_offset {reg}, {frame[2]}\n"
    add = re.fullmatch(r"r(\d+) \+= r(\d+)", text)
    if add:
        return instruction("add.rr", text, d=int(add[1]), s=int(add[2]))
    add = re.fullmatch(r"r([0-7]) \+= (\d+)", text)
    if add and int(add[2]) < 32:
        return instruction("add.ri.u5", text, r=int(add[1]), n=int(add[2]))
    return line


def predicate(lines):
    # Allow one forward branch around up to four individual operations.
    # A new block, a parallel pair or a directive emitting bytes is unsafe.
    branch = re.compile(r"if \(r(\d+) != (-?\d+)\) goto (\.LBB\d+_\d+)")
    candidates = [(i, m) for i, line in enumerate(lines) if (m := branch.fullmatch(line.strip()))]
    if len(candidates) != 1:
        raise ValueError("Expected one forward comparison for the drag step")
    index, match = candidates[0]
    reg, value, target = match.groups()
    count = 0
    for line in lines[index + 1:]:
        text = line.strip()
        if text == target + ":":
            break
        if not text or text.startswith((";", ".loc\t")) or re.fullmatch(r"\.Ltmp\d+:", text):
            continue
        if not re.fullmatch(r"r\d+ = r\d+ (?:<< \d+|/ r\d+ \([su]\))", text):
            raise ValueError(f"Unexpected operation inside predicate: {text}")
        count += 1
    else:
        raise ValueError(f"Missing end of predicate {target}")
    if not 1 <= count <= 4 or not -2048 <= int(value) < 2048:
        raise ValueError("Comparison or block length outside PI32v2 predicate limits")
    lines[index] = instruction("if.eq.ri.s12", f"if (r{reg} == {value}) execute {count}",
                               r=int(reg), n=int(value) & 0xfff, t=count - 1, e=0)


def assemble_step(lines, release_size):
    predicate(lines)
    # The assembler can only shorten a branch to a local label. The
    # preceding track_release stays in LTO for register allocation in
    # the button scanner. Measure its native size, then verify the actual
    # short branch against its LTO destination at every link.
    jumps = [i for i, line in enumerate(lines) if line.strip() == "goto track_release"]
    if len(jumps) != 1 or release_size <= 0 or release_size % 2:
        raise ValueError("Expected a tail branch to the preceding release routine")
    lines[jumps[0]] = ("\t.globl __track_release_jump\n__track_release_jump:\n"
                       f"\tgoto (track_load_step-{release_size})\n")
    return "".join(map(assemble_line, lines))


if __name__ == "__main__":
    with open(sys.argv[1], "rb") as stream:
        table = ELFFile(stream).get_section_by_name(".symtab")
        release, = table.get_symbol_by_name("track_release")
        sys.stdout.write(assemble_step(sys.stdin.readlines(), release["st_size"]))
