"""Apply BR23 task placement and register allocation to the Bluetooth C task."""

import os
import re
import sys

from .task_assembly import Line, encode, fingerprint, index, parse


# Check the compiler's own assembly, including its switch labels and constant
# object. Edits that change liveness or control flow use ordinary compilation.
CLANG_INPUT = "f33cc4835dec2953507561b33414ee76891f30ac12d0c2e73cb4287b8c230614"


def chains(lines, order):
    """Place chains of basic blocks, preserving both successors at every cut."""
    starts = {name: index(lines, name + ":") for name in order}
    source = sorted(starts, key=starts.get)
    following = dict(zip(source, source[1:]))
    if source[-1] != order[-1]:
        raise ValueError("The terminal chain must stay last")
    output = lines[:starts[source[0]]]
    for name, successor in zip(order, order[1:]):
        old = following[name]
        block = lines[starts[name]:starts[old]]
        end = block[-1]
        if end.text == "goto " + successor:
            block.pop()
        elif successor != old and not end.text.startswith("goto "):
            if end.text.startswith("if "):
                # The new fall-through must be the original taken edge.
                condition, target = end.text.rsplit(" goto ", 1)
                if target != successor or " != " not in condition:
                    raise ValueError(f"Unexpected branch at {name}")
                end.text = condition.replace(" != ", " == ") + " goto " + old
            else:
                block.append(Line("goto " + old, end.location))
        output.extend(block)
    output.extend(lines[starts[order[-1]]:])
    return output


def place(lines):
    # Two fall-through blocks have no label until the branch is inverted.
    for branch, name in (("if ((r0 & 1) != 0) goto .LBB0_137", ".Lconnected"),
                         ("if (r0 != 49) goto .LBB0_169", ".Lextended")):
        lines.insert(index(lines, branch) + 1, Line(name + ":"))

    # Clang labels at chain heads. Leave the tables with their dispatches.
    # Keeping the cold paths at the end also keeps the short branches in range.
    order = [
        7, 6, 21, 33, 26, 38, 44, 42,       # startup, cable and pairing
        71, 53, 75, 88, 78, 105,             # reconnect and profile selection
        137, 136, 165, ".Lconnected", 141, 140, 142,  # HID state
        169, 161, 90, 176, ".Lextended", 175, 178,   # reports and delays
        184, 182, 189,                        # shutdown and message loop
    ]
    return chains(lines, [f".LBB0_{x}" if isinstance(x, int) else x for x in order])


def allocate(lines, usb_ipra):
    # All task-wide values live in callee-saved registers. The USB detach
    # pointer has a shorter lifetime across one register-preserving tail call.
    saved = {9: 13, 10: 11, 11: 10, 12: 15, 13: 9, 15: 12}
    for line in lines:
        if not line.text.startswith("."):
            line.text = re.sub(r"\br(\d+)\b", lambda m: f"r{saved.get(int(m[1]), m[1])}", line.text)

    if not usb_ipra:
        return

    # The board wrapper jumps to usb_disable. Its use of only r0 and r1
    # is a link-time invariant checked on the final ELF.
    for i, line in enumerate(lines):
        if line.text != "call board_disconnect_usb":
            continue
        if lines[i-2].text != "r6 = r8 + 224":
            raise ValueError("Missing USB state base")
        end = next(j for j in range(i+1, len(lines)) if lines[j].text == "[r6+104] |= 0x10000000")
        for item in lines[i-2:end+1]:
            item.text = re.sub(r"\br6\b", "r2", item.text)


def schedule(lines):
    # Move the constant paired with the second stack spill to the other
    # issue slot. The '#' belongs to the parallel issue, not the constant.
    a, b, c = (index(lines, t) for t in ("r12 = 7  #", "r15 = 1", "r9 = 3"))
    lines[a].text = lines[a].text.split("#")[0].strip()
    lines[b].text += "  #"
    lines[a], lines[b], lines[c] = lines[b], lines[c], lines[a]

    # Independent policy assignments and report header arguments.
    first = index(lines, ".LBB0_75:") + 1
    lines.insert(first+2, lines.pop(first))
    start = index(lines, ".LBB0_169:")
    identifier = next(i for i in range(start, len(lines)) if lines[i].text == "r1 = 63")
    lines[identifier], lines[identifier+1] = lines[identifier+1], lines[identifier]

    # Test sent before completed. Both comparisons skip the same delay.
    first = index(lines, ".LBB0_149:") + 1
    lines[first], lines[first+1] = lines[first+1], lines[first]
    phase = lines[index(lines, "if (r0 <= 2) goto .LBB0_177")]
    phase.text = phase.text.replace("<= 2", "< 3")


def bluetooth_assembly(source, usb_ipra=True):
    lines = parse(source, include_data=True)
    if fingerprint(lines) != CLANG_INPUT:
        return None
    allocate(lines, usb_ipra)
    schedule(lines)
    lines = place(lines)
    if usb_ipra:
        lines.insert(index(lines, "bluetooth_task:") + 1, Line("__bt_usb_preserves_r2:"))
    return "".join(encode(lines))


if __name__ == "__main__":
    result = bluetooth_assembly(sys.stdin, os.environ.get("BT_USB_IPRA", "1") != "0")
    if result is None:
        print("Bluetooth task changed, using ordinary Clang output", file=sys.stderr)
    else:
        sys.stdout.write(result)
