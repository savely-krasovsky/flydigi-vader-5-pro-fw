"""Shared PI32v2 task assembly, with debug locations and symbolic operands."""

from dataclasses import dataclass
from hashlib import sha256
import re

from .predicate import assemble_line, instruction


@dataclass
class Line:
    text: str
    location: str = ""


def parse(source, *, include_data=False):
    # Keep source locations and unwind directives. Clang's variable location
    # lists refer to registers and PC intervals that change during scheduling.
    lines = []
    location = ""
    source = iter(source)
    for raw in source:
        text = raw.split(";", 1)[0].strip()
        if not text or text.startswith(".Ltmp"):
            continue
        if text.startswith(".loc"):
            location = text
            continue
        lines.append(Line(text, "" if text.startswith(".") else location))
        if text == ".cfi_endproc":
            break
    else:
        return []

    # Never discard a helper function, constant or alias introduced by
    # an edit. Only location metadata may follow the single function.
    debug = False
    for raw in source:
        text = raw.split(";", 1)[0].strip()
        if not text or text.startswith(".file"):
            continue
        if re.match(r"\.section\s+\.debug_", text):
            debug = True
        elif include_data and not debug:
            # Include the task's constant object in the input fingerprint.
            lines.append(Line(text))
        elif not debug or text.startswith((".section", ".text", ".data", ".bss", ".pushsection",
                                           ".globl", ".weak", ".type", ".comm", ".set")):
            return []
    return lines


def index(lines, text):
    pos, = (i for i, line in enumerate(lines) if line.text == text)
    return pos


def fingerprint(lines):
    """Match code and data emitted by Clang before doing any scheduling."""
    body = "\n".join(line.text for line in lines if not line.text.startswith(".file"))
    return sha256(body.encode()).hexdigest()


def encode(lines):
    # R3's assembler shortens high-register spills and selects rotated
    # immediates for small constants. Use the compiler forms instead.
    location = ""
    for i, line in enumerate(lines):
        text = line.text
        if not text:
            continue
        if line.location and line.location != location:
            location = line.location
            yield location + "\n"
        spill = re.fullmatch(r"(?:\[sp\+(\d+)\] = r(\d+)|r(\d+) = \[sp\+(\d+)\])", text)
        compare = re.fullmatch(r"(ifs?) \(r(\d+) (>=|==|!=) (\d+)\) \{", text)
        add = re.fullmatch(r"\[r(\d+)\+(\d+)\] \+= (\d+)", text)
        if spill and int(spill[2] or spill[3]) >= 8:
            op = "st" if spill[1] else "ld"
            yield instruction(f"{op}.w.sp.l", text, r=int(spill[2] or spill[3]),
                              n=int(spill[1] or spill[4]) // 4)
        elif compare:
            end = next(j for j in range(i+1, len(lines)) if lines[j].text == "}")
            split = next((j for j in range(i+1, end) if lines[j].text == "} else {"), end)
            cond = {">=": "ge", "==": "eq", "!=": "ne"}[compare[3]]
            # Both counts are in instructions. The true count is biased by one.
            yield instruction(f"{compare[1]}.{cond}.ri.s12", text, r=int(compare[2]),
                              n=int(compare[4]), t=split-i-2, e=max(0, end-split-1))
            lines[split].text = lines[end].text = ""
        elif add:
            offset = int(add[2])
            if offset % 4:
                raise ValueError(f"Unaligned word update at {text}")
            yield instruction("rmw.add.s12", text, r=int(add[1]), n=offset // 4, m=int(add[3]))
        else:
            yield assemble_line(text + "\n")
