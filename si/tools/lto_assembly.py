"""Operate on the PI32v2 assembly emitted by the BR23 LTO code generator."""

from collections import defaultdict
from dataclasses import dataclass
from hashlib import sha256
import re

from .predicate import assemble_line, instruction


@dataclass(eq=False)
class Op:
    """Keep each operation's identity across moves, even for identical copies."""

    text: str
    location: str = ""

    def registers(self, mapping):
        def replace(match):
            reg = int(match[1])
            return "r" + str(mapping.get(reg, reg))

        self.text = re.sub(r"\br(\d+)\b", replace, self.text)
        return self

    def replace(self, old, new):
        if old not in self.text:
            raise ValueError(f"Expected {old!r} in {self.text}")
        self.text = self.text.replace(old, new)
        return self


class Function:
    """Split on Clang's local labels, preserving the inline jump tables."""

    def __init__(self, raw, symbol):
        header = re.search(r"^" + re.escape(symbol) + r":[^\n]*\n\.Lfunc_begin(\d+):\n", raw, re.M)
        if not header:
            raise ValueError(f"Missing assembly for {symbol}")
        self.id = header[1]
        self.begin = header.end()
        self.end = raw.index(".Lfunc_end" + self.id + ":", self.begin)
        self.blocks = {0: []}
        self.files = []
        self.markers = defaultdict(list)
        self.original = []
        current = self.blocks[0]
        location = ""
        # Clang assigns a different function number in the component link.
        local = re.compile(r"(\.LBB|\.GJTI[ELS])" + self.id + "_")
        for line in raw[self.begin:self.end].splitlines():
            text = line.partition(";")[0].strip()
            if not text or text.startswith(".Lcfi"):
                continue
            if text.startswith(".loc"):
                location = text
            elif text.startswith(".file"):
                self.files.append(text)
            elif text.startswith(".Ltmp"):
                self.markers[len(self.original)].append(text)
            else:
                text = local.sub(r"\1_", text)
                label = re.fullmatch(r"\.LBB_(\d+):", text)
                if label:
                    current = self.blocks[int(label[1])] = []
                else:
                    op = Op(text, location if not text.startswith(".") else "")
                    current.append(op)
                    self.original.append(op)

    def fingerprint(self):
        # A rep references a temporary label. Identify its destination in
        # this function, independently of debug labels in earlier functions.
        targets = {name[:-1]: i for i, group in self.markers.items() for name in group}
        body = "\n".join(op.text for op in self.ops())
        body = re.sub(r"\.Ltmp\d+\b", lambda m: ".end" + str(targets[m[0]]), body)
        # Trap labels are also numbered across the entire module. Retain
        # both their local ordering and which loop each branch names.
        traps = re.findall(r"^(\.Ltrap_loop_start\d+):$", body, re.M)
        if traps:
            numbers = {name: i for i, name in enumerate(traps)}
            body = re.sub(r"\.Ltrap_loop_start\d+\b",
                          lambda m: ".trap" + str(numbers[m[0]]), body)
        return sha256(body.encode()).hexdigest()

    def ops(self):
        for label, block in self.blocks.items():
            if label:
                yield Op(f".LBB_{label}:")
            yield from block

    def registers(self, start, stop, mapping):
        for label, block in self.blocks.items():
            if start <= label < stop:
                for op in block:
                    op.registers(mapping)

    def render(self):
        # The line number travels with the operation. Scope boundaries in
        # .debug_ranges must stay monotonic when two instructions trade places.
        ops = list(self.ops())
        indices = {op: i for i, op in enumerate(ops)}
        labels = defaultdict(list)
        previous = 0
        for index, markers in self.markers.items():
            while index < len(self.original) and self.original[index] not in indices:
                index += 1
            if index < len(self.original):
                previous = max(previous, indices[self.original[index]])
            else:
                previous = len(ops)
            labels[previous].extend(markers)
        yield from self.files
        location = ""
        for i, op in enumerate(ops):
            yield from labels.get(i, ())
            if op.location and op.location != location:
                yield op.location
                location = op.location
            yield re.sub(r"(\.LBB|\.GJTI[ELS])_", r"\g<1>" + self.id + "_", op.text)
        yield from labels.get(len(ops), ())


# The R3 assembly parser and the machine code emitter use different
# defaults for several real instructions. Select the compiler's forms
# from the symbolic operands, including both lengths of an if/else packet.
CONDITIONS = {"==": "eq", "!=": "ne", "<=": "le", ">=": "ge", ">": "gt", "<": "lt"}
COMPARE = re.compile(r"(ifs?) \(r(\d+) (>=|==|!=|>|<|<=) (-?\d+)\) \{")
SPILL = re.compile(r"(?:\[sp\+(\d+)\] = r(\d+)|r(\d+) = \[sp\+(\d+)\])")
UPDATE = re.compile(r"\[r(\d+)\+(\d+)\] \+= (-?\d+)")
PARALLEL = re.compile(r"r(\d+) \+= r(\d+)\s+#")


def predicate(lines, start, comparison):
    counts = [0, 0]
    arm = 0
    for i in range(start + 1, len(lines)):
        text = lines[i].partition(";")[0].strip()
        if not text or text.startswith(".") or text.endswith(":"):
            continue
        if text == "}":
            lines[i] = ""
            break
        if text == "} else {":
            arm = 1
            lines[i] = ""
        else:
            counts[arm] += 1
    else:
        raise ValueError("Unterminated predicated block")
    condition = CONDITIONS[comparison[3]]
    return instruction(f"{comparison[1]}.{condition}.ri.s12", comparison[0],
                       r=int(comparison[2]), n=int(comparison[4]) & 4095,
                       t=counts[0] - 1, e=counts[1])


def encode(raw):
    """Translate R3 compiler syntax for its assembler, leaving DWARF intact."""
    body, debug, tail = raw.partition("\t.section\t.debug_")
    lines = body.splitlines(keepends=True)
    ends = set()
    for i, line in enumerate(lines):
        text = line.partition(";")[0].strip()
        if not text:
            continue
        if text.startswith(".cfi_offset"):
            lines[i] = assemble_line(line)
        elif text in ends:
            ends.remove(text)
            lines[i] = "}\n" + line
        elif text.startswith(".") or text.endswith(":"):
            continue
        elif text == "dummy":
            lines[i] = ""
        elif repeat := re.fullmatch(r"rep (\.Ltmp\d+) (\w+)", text):
            ends.add(repeat[1] + ":")
            lines[i] = "rep " + repeat[2] + " {\n"
        elif spill := SPILL.fullmatch(text.replace("[sp]", "[sp+0]")):
            reg = int(spill[2] or spill[3])
            if reg >= 8:
                op = "st" if spill[1] else "ld"
                lines[i] = instruction(op + ".w.sp.l", text, r=reg, n=int(spill[1] or spill[4]) // 4)
        elif comparison := COMPARE.fullmatch(text):
            upper = 2048 if comparison[1] == "ifs" else 4096
            if -2048 <= int(comparison[4]) < upper:
                lines[i] = predicate(lines, i, comparison)
        elif pair := PARALLEL.fullmatch(text):
            lines[i] = instruction("add.rr.p", text, d=int(pair[1]), s=int(pair[2]))
        elif add := UPDATE.fullmatch(text):
            if int(add[2]) % 4:
                raise ValueError(f"Unaligned word update at {text}")
            if -2048 <= int(add[3]) < 2048:
                lines[i] = instruction("rmw.add.s12", text, r=int(add[1]),
                                       n=int(add[2]) // 4, m=int(add[3]) & 4095)
        elif " += " in text:
            lines[i] = assemble_line(line)
    if ends:
        raise ValueError(f"Missing loop ends {sorted(ends)}")
    return "".join(lines) + debug + tail
