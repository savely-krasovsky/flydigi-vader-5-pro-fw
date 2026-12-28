"""Use a stack-relative va_arg in the PI32v2 link event sender."""

import re
import sys


def local_cursor(ir):
    # Only duplicate the constant field address. va_copy and va_end keep
    # their original pointer and the cursor itself still lives in the record.
    addresses = re.findall(
        r"^  (%\d+) = (getelementptr inbounds %struct\.LinkEvent, %struct\.LinkEvent\* %\d+, "
        r"i32 0, i32 1(?:, !dbg !\d+)?)$", ir, re.MULTILINE)
    if len(addresses) != 1 or "%event.cursor" in ir:
        raise ValueError("Expected one link event cursor address")
    pointer, expression = addresses[0]
    use = rf"^  (%\d+ = va_arg i8\*\*) {pointer}, i32\b"
    updated, count = re.subn(use, rf"  %event.cursor = {expression}\n  \1 %event.cursor, i32",
                             ir, flags=re.MULTILINE)
    if count != 1:
        raise ValueError("Expected one va_arg from the link event cursor")
    return updated


if __name__ == "__main__":
    sys.stdout.write(local_cursor(sys.stdin.read()))
