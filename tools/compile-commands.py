"""Add the sources of main/ or si/ to compile_commands.json at the top of the
repository, for clangd and CLion:

    compile-commands.py PART SOURCE... -- FLAG... [--next SOURCE... -- FLAG...]

The flags are the ones "make lint" gives clang-tidy, and the paths in them
count from the directory PART, which the entries name as theirs. Entries with
another directory are of other parts of the repository and stay as they are.
"""

import json
import sys
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[1]
OUTPUT = REPOSITORY / "compile_commands.json"


def commands(part, args):
    """Each source group has its own include paths."""
    while args:
        end = args.index("--next") if "--next" in args else len(args)
        split = args.index("--", 0, end)
        flags = args[split + 1:end]
        for source in args[:split]:
            yield {"directory": part.as_posix(), "file": (part / source).as_posix(),
                   "arguments": ["clang", *flags, "-c", source]}
        args = args[end + 1:]


def main():
    part = REPOSITORY / sys.argv[1]
    rows = json.loads(OUTPUT.read_text()) if OUTPUT.exists() else []
    rows = [row for row in rows if Path(row["directory"]).name != part.name]
    added = list(commands(part, sys.argv[2:]))
    rows.extend(added)
    OUTPUT.write_text(json.dumps(rows, indent=1) + "\n")
    print(f"compile_commands.json: {len(added)} sources of {part.name}/")


if __name__ == "__main__":
    main()
