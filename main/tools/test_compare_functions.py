"""Run compare-functions.py over made-up listings, one for each thing it tells apart."""
import importlib.util
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("compare_functions", HERE / "compare-functions.py")
compare_functions = importlib.util.module_from_spec(spec)
spec.loader.exec_module(compare_functions)


def listing(base, **functions):
    """What objdump -d prints for the functions, laid out from base on."""
    lines, address = ["", "out/main.elf:     file format elf32-littlearm", ""], base
    for name, body in functions.items():
        lines.append(f"{address:08x} <{name}>:")
        for text in body:
            lines.append(f" {address:x}:\t{text.format(base=base, here=address)}")
            address += 2
        lines.append("")
    return "\n".join(lines)


LOOP = ["push\t{{r4, lr}}", "cmp\tr0, #0", "bne.n\t{here:x} <{name}+0x2>", "bl\t{base:x} <first>", "pop\t{{r4, pc}}"]


def body(name, *more):
    return [text.replace("{name}", name) for text in LOOP] + list(more)


OLD = dict(first=["bx\tlr"], stays=body("stays", ".word\t0x20000010"), grows=body("grows"),
           old_name=body("old_name"), goes=["movs\tr0, #1", "bx\tlr"], tiny=["bx\tlr"])
NEW = dict(first=["bx\tlr"], stays=body("stays", ".word\t0x20000480"), grows=body("grows", "nop"),
           new_name=body("new_name"), comes=["movs\tr0, #2", "bx\tlr"], small=["bx\tlr"])


def main():
    old = compare_functions.functions(listing(0x08005000, **OLD))
    new = compare_functions.functions(listing(0x08006000, **NEW))
    # Another address, another literal and another name leave the instructions equal.
    assert old["stays"] == new["stays"] and old["old_name"] == new["new_name"]
    assert old["stays"][2:4] == ["bne.n <self+0x2>", "bl <first>"] and old["stays"][-1] == ".word"
    changed, renamed, removed, added = compare_functions.compare(old, new)
    assert changed == ["grows"]
    assert renamed == [("old_name", "new_name")]
    # One instruction is too little to tell a renamed function by.
    assert removed == ["goes", "tiny"] and added == ["comes", "small"]
    assert compare_functions.compare(old, old) == ([], [], [], [])
    print("Function comparison: moved, changed, renamed, removed and added functions passed")


if __name__ == "__main__":
    main()
