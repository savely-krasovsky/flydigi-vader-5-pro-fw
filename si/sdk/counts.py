"""Use the old count for two signed tests in the BR23 bigint LLVM input."""

import re
import sys
from collections import Counter


def restore(lines):
    # The SDK declares both decrements to have no signed wrap. For every
    # defined decrement, (n - 1) > 0 iff n > 1. Leave the decrement, its
    # stores and the loop's back edge intact. Match operands by SSA name.
    functions = ("bi_free", "comp_right_shift")
    changed = Counter()
    function = None
    for line in lines:
        if line.startswith("define "):
            function = next((name for name in functions if f"@{name}(" in line), None)
            decrements = {}
        elif line.startswith("}"):
            function = None
        if function:
            decrement = re.match(r"  (%\d+) = add nsw i32 (%\d+), -1\b", line)
            if decrement:
                decrements[decrement[1]] = decrement[2]
            test = re.match(r"  %\d+ = icmp sgt i32 (%\d+), 0\b", line)
            if test and test[1] in decrements:
                line = line[:test.start(1)] + decrements[test[1]] + ", 1" + line[test.end():]
                changed[function] += 1
        yield line
    if changed != Counter(functions):
        raise ValueError(f"Unexpected BR23 counter tests: {changed}")


if __name__ == "__main__":
    sys.stdout.writelines(restore(sys.stdin))
