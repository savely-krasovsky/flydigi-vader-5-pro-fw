"""Check timer capacity and zero-size allocation in unmodified system archives."""

import argparse
import re
from pathlib import Path

from abi import DEFAULT, archive_history, modules, tree_archives


def timer_capacity(ir):
    """Read array and element sizes in bits, independent of the LLVM initializer."""
    records = dict(re.findall(r"^(!\d+) = (.+)$", ir, re.MULTILINE))
    pools = [v for v in records.values() if '!DIGlobalVariable(name: "timer_pool",' in v]
    if len(pools) != 1:
        raise ValueError("Missing or ambiguous timer pool")

    def field(record, key):
        match = re.search(rf"\b{key}: (!?\d+)", record)
        if not match:
            raise ValueError(f"Missing timer {key}")
        return match[1]

    array = records[field(pools[0], "type")]
    item = records[field(array, "baseType")]
    if "DW_TAG_array_type" not in array or 'name: "sys_timer"' not in item:
        raise ValueError("Unexpected timer pool type")
    bits = int(field(item, "size"))
    size = int(field(array, "size"))
    if not bits or not size or bits % 8 or size % bits:
        raise ValueError("Invalid timer dimensions")
    return size // bits, bits // 8


def zero_assertion(ir):
    """Recognize only the direct zero-size guard at entry to pvPortMalloc."""
    body = re.search(r"^define [^\n]*@pvPortMalloc\(i32(?: (%[.\w]+))?\).*?^}", ir, re.M | re.S)
    if not body:
        return False
    argument = re.escape(body[1] or "%0")
    guard = (rf"^  (%[.\w]+) = icmp eq i32 {argument}, 0(?:, [^\n]*)?\n"
             r"  br i1 \1, label %([.\w]+), label %[^\n]+\n\s*"
             r"(?:; <label>:)?\2:[^\n]*\n"
             r"  (?:tail )?call [^\n]*@vAssertCalled\([^\n]*\n  unreachable")
    return bool(re.search(guard, body[0].split("@local_irq_disable")[0], re.M))


def timer_programming(ir):
    body = re.search(r"^define [^\n]*@__usr_timer_add\(.*?^}", ir, re.M | re.S)
    if not body:
        return "-"
    return "yes" if "@timer1_run(" in body[0] else "no"


def report(repo, tools, tree):
    archives = (tree_archives(repo, tree, "system.a") if tree else
                archive_history(repo, "system.a"))
    print("Path Blob Timers RecordBytes ZeroAllocation CallsTimer1")
    for path, blob in archives:
        timer, heap = modules(repo, tools, blob, ("timer", "heap_mmu"))
        capacity = timer_capacity(timer) if timer else ("-", "-")
        guard = "assert" if heap and zero_assertion(heap) else "unknown"
        print(path, blob, *capacity, guard, timer_programming(timer or ""), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("--tools", type=Path,
                        default=DEFAULT / "toolchain/jieli-linux-toolchains-20260730.1/pi32v2")
    parser.add_argument("--tree", metavar="REVISION", help="inspect one tree instead of AC63 history")
    args = parser.parse_args()
    report(args.sdk, args.tools, args.tree)
