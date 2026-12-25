"""compare-functions.py objdump old.elf new.elf: which functions a change touched.

Disassembles both images and compares them function by function. Addresses
are left out, so a function that only moved is the same: a branch keeps its
target as a name and an offset, and a literal keeps its place and loses its
value. A function that is gone from under its name and is found again, with
the same instructions, under another counts as renamed. A change that should
not have changed the code shows here as an empty list.
"""
import collections
import re
import subprocess
import sys

LABEL = re.compile(r"^[0-9a-f]+ <([^>]+)>:$")
INSTRUCTION = re.compile(r"^\s*[0-9a-f]+:\s+(.*)$")
TARGET = re.compile(r"\b[0-9a-f]{7,8} <([^>+]+)(\+0x[0-9a-f]+)?>")
LITERAL = re.compile(r"\.word\s+0x[0-9a-f]+")
# A function this short is found again under too many names to call it renamed.
SHORTEST_RENAMED = 4


def functions(listing):
    """The instructions of each function in the output of objdump -d, without
    their addresses. A branch inside its own function names it as "self", so
    that a renamed function still compares equal."""
    found, name = {}, None
    for line in listing.splitlines():
        label = LABEL.match(line)
        if label:
            name = label[1]
            found[name] = []
            continue
        instruction = INSTRUCTION.match(line)
        if instruction and name is not None:
            text = instruction[1].split(";")[0].strip()

            def target(match, name=name):
                return f"<{'self' if match[1] == name else match[1]}{match[2] or ''}>"

            text = LITERAL.sub(".word", TARGET.sub(target, text))
            found[name].append(re.sub(r"\s+", " ", text))
    return found


def compare(old, new):
    """The names of the functions that changed, were renamed as (old, new),
    were removed and were added."""
    changed = sorted(name for name in old if name in new and old[name] != new[name])
    gone = [name for name in old if name not in new]
    fresh = collections.defaultdict(list)
    for name in sorted(new):
        if name not in old:
            fresh[tuple(new[name])].append(name)
    renamed, removed = [], []
    for name in sorted(gone):
        same = fresh.get(tuple(old[name]))
        if same and len(old[name]) >= SHORTEST_RENAMED:
            renamed.append((name, same.pop(0)))
        else:
            removed.append(name)
    added = sorted(name for names in fresh.values() for name in names)
    return changed, renamed, removed, added


def disassemble(objdump, elf):
    done = subprocess.run([objdump, "-d", "--no-show-raw-insn", elf], capture_output=True, text=True, check=True)
    return functions(done.stdout)


def main():
    if len(sys.argv) != 4:
        raise SystemExit(f"usage: {sys.argv[0]} objdump old.elf new.elf")
    objdump, old_elf, new_elf = sys.argv[1:]
    old, new = disassemble(objdump, old_elf), disassemble(objdump, new_elf)
    changed, renamed, removed, added = compare(old, new)
    same = len(set(old) & set(new)) - len(changed)
    print(f"{same} functions are the same, {len(changed)} changed, {len(renamed)} renamed, "
          f"{len(removed)} removed, {len(added)} added")
    for name in changed:
        print(f"  changed  {name}: {len(old[name])} -> {len(new[name])} instructions")
    for before, after in renamed:
        print(f"  renamed  {before} -> {after}")
    for name in removed:
        print(f"  removed  {name}: {len(old[name])} instructions")
    for name in added:
        print(f"  added    {name}: {len(new[name])} instructions")


if __name__ == "__main__":
    main()
