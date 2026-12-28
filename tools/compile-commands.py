"""Add the sources of main/ or si/ to compile_commands.json at the top of the
repository, for clangd and CLion:

    compile-commands.py PART SOURCE... -- FLAG...

The flags are the ones "make lint" gives clang-tidy, and the paths in them
count from the directory PART, which the entries name as theirs. Entries with
another directory are of other parts of the repository and stay as they are.
"""

import json
import sys
from pathlib import Path

REPOSITORY = Path(__file__).resolve().parents[1]
OUTPUT = REPOSITORY / "compile_commands.json"


def main():
    split = sys.argv.index("--")
    part = REPOSITORY / sys.argv[1]
    sources, flags = sys.argv[2:split], sys.argv[split + 1:]
    rows = json.loads(OUTPUT.read_text()) if OUTPUT.exists() else []
    rows = [row for row in rows if Path(row["directory"]).name != part.name]
    for source in sources:
        rows.append({"directory": part.as_posix(), "file": (part / source).as_posix(),
                     "arguments": ["clang", *flags, "-c", source]})
    OUTPUT.write_text(json.dumps(rows, indent=1) + "\n")
    print(f"compile_commands.json: {len(sources)} sources of {part.name}/")


if __name__ == "__main__":
    main()
