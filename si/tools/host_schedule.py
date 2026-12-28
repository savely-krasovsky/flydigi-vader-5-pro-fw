"""Schedule the C host task for the BR23 register and mailbox layout."""

from dataclasses import dataclass
from hashlib import sha256
import re
import sys

from .predicate import assemble_line, instruction


# These live ranges are specific to the pinned compiler. Check its *input*
# to this pass, before scheduling, assembly or linking. A modified task
# can always be built normally. Source paths and line numbers are immaterial.
CLANG_INPUT = "a9942384101c2f668f6f1a31fc7655134b032387edb2dc40c1ab3a5c8993670f"


@dataclass
class Line:
    text: str
    location: str = ""


def parse(source):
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
        elif not debug or text.startswith((".section", ".text", ".data", ".bss", ".pushsection",
                                           ".globl", ".weak", ".type", ".comm", ".set")):
            return []
    return lines


def index(lines, text):
    pos, = (i for i, line in enumerate(lines) if line.text == text)
    return pos


def allocate(lines):
    # Rotate only callee-saved registers. The four reply pointers have
    # already been spilled when the peer loop starts. The loop uses three
    # of those physical registers for its own values until the reload.
    saved = {4: 9, 5: 4, 9: 12, 12: 13, 13: 15, 14: 5, 15: 14}
    peers = {**saved, 5: 12, 12: 4, 9: 13}
    start = index(lines, "r5 = r11 + 5374")
    end = index(lines, "r8 = [sp+20]")
    slots = {24: 28, 28: 24}
    for i, line in enumerate(lines):
        if line.text.startswith("."):
            continue
        registers = peers if start <= i < end else saved

        def rename(match):
            reg = int(match[1])
            return f"r{registers.get(reg, reg)}"

        text = re.sub(r"\br(\d+)\b", rename, line.text)
        # Exchange the two spill slots for the address and its expected prefix.
        line.text = re.sub(r"\[sp\+(24|28)\]", lambda m: f"[sp+{slots[int(m[1])]}]", text)
    # Only the low register can take the compact increment.
    stride = lines[index(lines, "r12 += 38")]
    stride.text = stride.text.replace("+=", "= r12 +")
    counter = lines[index(lines, "r4 = r4 + 1")]
    counter.text = counter.text.replace("= r4 +", "+=")


def place_events(lines):
    # The task jumps through a table of relative labels. All three cuts
    # follow unconditional jumps, so none breaks a fall-through edge.
    table = index(lines, "tbb [r0]") + 2
    event, acl = (re.search(r"\((\.LBB\w+)-", item.text)[1] for item in lines[table:table+2])
    a, b = index(lines, acl + ":"), index(lines, event + ":")
    c = index(lines, "call classic_release_acl") - 2
    if not a < b < c or any(not lines[i-1].text.startswith("goto ") for i in (a, b, c)):
        raise ValueError("Unrecognized host message dispatch")
    lines[a:c] = lines[b:c] + lines[a:b]


def schedule(lines):
    # Pair the address setup with the peer offset. The inbox address
    # and the constant used to initialize the host can wait until the end.
    inbox = lines.pop(index(lines, "r9 = sp + 44"))
    one = lines.pop(index(lines, "r5 = 1  #"))
    one.text = one.text.split("#")[0].strip()
    offset = lines.pop(index(lines, "r14 = 626  #"))
    lines.insert(index(lines, "r0 = sp + 98") + 1, offset)
    lines.insert(index(lines, "r11 = controller_memory") - 1, inbox)
    lines.insert(index(lines, "r11 = controller_memory") + 1, one)

    # Set up the copy argument alongside the first profile marker store.
    first = index(lines, "b[r4+0] = r0")
    lines.insert(first, lines.pop(first+2))

    # Materialize the catalog displacement inside the template copy.
    # The temporary dies before r2 is reused for the stack address.
    start = index(lines, "r4 = 2453")
    load = lines.pop(start)
    fetch = next(i for i in range(start, len(lines)) if lines[i].text == "r1 = b[r1+r4] (u)")
    load.text = load.text.replace("r4", "r2")
    lines[fetch].text = lines[fetch].text.replace("r4", "r2")
    lines.insert(fetch, load)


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
        compare = re.fullmatch(r"(ifs?) \(r(\d+) (>=|==) (\d+)\) \{", text)
        add = re.fullmatch(r"\[r(\d+)\+0\] \+= (\d+)", text)
        if spill and int(spill[2] or spill[3]) >= 8:
            op = "st" if spill[1] else "ld"
            yield instruction(f"{op}.w.sp.l", text, r=int(spill[2] or spill[3]),
                              n=int(spill[1] or spill[4]) // 4)
        elif compare:
            end = next(j for j in range(i+1, i+6) if lines[j].text == "}")
            cond = "ge" if compare[3] == ">=" else "eq"
            yield instruction(f"{compare[1]}.{cond}.ri.s12", text, r=int(compare[2]),
                              n=int(compare[4]), t=end-i-2, e=0)
            lines[end].text = ""
        elif add:
            yield instruction("rmw.add.s12", text, r=int(add[1]), n=0, m=int(add[2]))
        else:
            yield assemble_line(text + "\n")


def host_assembly(source):
    lines = parse(source)
    body = "\n".join(line.text for line in lines if not line.text.startswith(".file"))
    if sha256(body.encode()).hexdigest() != CLANG_INPUT:
        return None
    allocate(lines)
    place_events(lines)
    schedule(lines)
    return "".join(encode(lines))


if __name__ == "__main__":
    result = host_assembly(sys.stdin)
    if result is None:
        print("Host task changed, using ordinary Clang output", file=sys.stderr)
    else:
        sys.stdout.write(result)
