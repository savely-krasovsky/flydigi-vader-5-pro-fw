"""Which lines of the sources the tests execute in the image under test.

    python tests/lines.py out/si/si.elf out/si/lines.json [directory ...]

The second file has the addresses that line_trace.py recorded. This prints
the totals for each top-level directory. For each named directory, such as
sdk/cpu/br23, it also lists the missed lines in that directory and its
subdirectories. SI_PLATFORM locates the SDK compiled as sdk/. The patched
Soundbox sources live beside the ELF under soundbox/.

A line counts when the image has an instruction for it, and is reached when
one of its instructions ran. So a line of a function that the linker removed
is not counted, and neither is a branch within a line.
"""

import json
import os
import sys
from collections import defaultdict
from pathlib import Path

from elftools.elf.constants import SH_FLAGS
from elftools.elf.elffile import ELFFile

SOURCES = Path(__file__).parent.parent
PLATFORM = Path(os.environ.get("SI_PLATFORM", SOURCES / "sdk"))


def line_table(elf):
    """Every (first address, end, file, line) of the code that the image has.
    The line program of a function that the linker removed starts at zero,
    outside the sections of code."""
    code = [range(section["sh_addr"], section["sh_addr"] + section["sh_size"])
            for section in elf.iter_sections() if section["sh_flags"] & SH_FLAGS.SHF_EXECINSTR]
    # The linker has already applied the relocations it keeps.
    dwarf = elf.get_dwarf_info(relocate_dwarf_sections=False)
    for unit in dwarf.iter_CUs():
        program = dwarf.line_program_for_CU(unit)
        if program.header["version"] > 4:
            raise ValueError("DWARF 5 numbers the files of a line program from zero")
        files, directories = program["file_entry"], program["include_directory"]
        previous = None
        for entry in program.get_entries():
            state = entry.state
            if state is None:
                continue
            if previous is not None and state.address > previous.address:
                file = files[previous.file - 1]
                # Directory zero is the one that the compiler ran in, si/.
                directory = directories[file.dir_index - 1].decode() if file.dir_index else ""
                if any(previous.address in section for section in code):
                    yield (previous.address, state.address,
                           Path(directory, file.name.decode()), previous.line)
            previous = None if state.end_sequence else state


def source_lines(elf, output):
    """The instructions of each available source line, as
    {file: {line: [range of addresses]}}."""
    lines = defaultdict(lambda: defaultdict(list))
    for start, end, file, line in line_table(elf):
        # Compiler headers use paths from the checkout root. With a separate
        # output directory, generated sources can have absolute paths.
        if file.is_absolute():
            continue
        if file.parts[0] == "sdk":
            source = PLATFORM / file.relative_to("sdk")
        elif file.parts[0] == "soundbox":
            source = output / file
        else:
            source = SOURCES / file
        if source.is_file():
            lines[file.as_posix()][line].append(range(start, end))
    return lines


def runs(missed, lines):
    """Join the lines not reached that have no reached line between them."""
    result, order = [], {line: index for index, line in enumerate(sorted(lines))}
    for line in sorted(missed):
        if result and order[result[-1][1]] + 1 == order[line]:
            result[-1][1] = line
        else:
            result.append([line, line])
    return " ".join(str(first) if first == last else f"{first}-{last}" for first, last in result)


def in_directory(file, directory):
    return file.startswith(directory.rstrip("/") + "/")


def report(lines, visited, listed):
    reached = {file: {line for line, code in of_file.items()
                      if not all(visited.isdisjoint(instructions) for instructions in code)}
               for file, of_file in lines.items()}
    totals = defaultdict(lambda: [0, 0])
    for file, of_file in lines.items():
        for total in totals[file.split("/")[0]], totals["all"]:
            total[0] += len(reached[file])
            total[1] += len(of_file)
    for directory, (count, total) in sorted(totals.items(), key=lambda item: -item[1][1]):
        yield f"{directory:<10} {count:>6}/{total:<6} {count / total:.1%}"
    for file, of_file in sorted(lines.items()):
        missed = of_file.keys() - reached[file]
        if missed and any(in_directory(file, directory) for directory in listed):
            yield f"{file}: {len(missed)} of {len(of_file)} lines not reached: {runs(missed, of_file)}"


def main(elf, record, *listed):
    with open(elf, "rb") as source:
        lines = source_lines(ELFFile(source), Path(elf).parent)
    unknown = {directory for directory in listed
               if not any(in_directory(file, directory) for file in lines)}
    if unknown:
        sys.exit(f"No code from {', '.join(sorted(unknown))} in {elf}")
    visited = set(json.loads(Path(record).read_text()))
    print("\n".join(report(lines, visited, listed)))


if __name__ == "__main__":
    main(*sys.argv[1:])
