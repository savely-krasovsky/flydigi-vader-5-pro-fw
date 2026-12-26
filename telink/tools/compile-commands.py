"""Add the Telink sources to compile_commands.json at the top of the
repository, for clangd, clang-tidy and CLion.

TC32 is not a clang target, so the entries name clang with a Thumb target
and the layout options of the real build. The first target listed supplies
the flags for the shared sources. The entries name the top of the repository
as their directory. Entries with another directory are of other parts of the
repository and stay as they are.
"""

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REPOSITORY = ROOT.parent
DEFINES = {"controller": "F5_CONTROLLER", "dongle": "F5_DONGLE"}


def entries(sdk, libc, target, seen):
    # The SDK and C library count as system headers, so they raise no warnings.
    system = [sdk / "chip/B80/drivers", sdk / "chip/B80/drivers/lib/include", sdk / "common",
              sdk / "demo/vendor/common/B80/calibration", libc]
    flags = ["clang", "--target=arm-none-eabi", "-mthumb", "-ffreestanding", "-std=gnu99",
             "-fshort-enums", "-fshort-wchar", "-fpack-struct", "-fms-extensions",
             "-Wall", "-Wextra", f"-D{DEFINES[target]}", "-DMCU_CORE_B80=1"]
    flags += [f"-I{(ROOT / folder).as_posix()}" for folder in (target, "common")]
    flags += [f"-isystem{path.as_posix()}" for path in system]
    sources = [*sorted((ROOT / target).glob("*.c")), *sorted((ROOT / "common").glob("*.c"))]
    for source in sources:
        if source not in seen:
            seen.add(source)
            yield {"directory": REPOSITORY.as_posix(), "file": source.as_posix(),
                   "arguments": [*flags, "-c", source.as_posix()]}


def main():
    sdk, tools, first = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), sys.argv[3]
    libc = tools.parent / "tc32-elf/include"
    seen, rows = set(), []
    for target in (first, *(name for name in DEFINES if name != first)):
        rows.extend(entries(sdk, libc, target, seen))
    count = len(rows)
    output = REPOSITORY / "compile_commands.json"
    others = json.loads(output.read_text()) if output.exists() else []
    rows += [row for row in others if Path(row["directory"]).name != REPOSITORY.name]
    output.write_text(json.dumps(rows, indent=1) + "\n")
    print(f"compile_commands.json: {count} Telink sources, shared code as {first}")


if __name__ == "__main__":
    main()
