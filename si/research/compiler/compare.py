"""Compare two PI32v2 builds of the same source and link profile."""

import argparse
from pathlib import Path

from elftools.elf.elffile import ELFFile


def load_image(path):
    with path.open("rb") as stream:
        elf = ELFFile(stream)
        segments = []
        for part in elf.iter_segments(type="PT_LOAD"):
            data = part.data()
            if len(data) != part["p_filesz"]:
                raise ValueError(f"{path}: truncated load segment")
            segments.append((part["p_paddr"], part["p_vaddr"], part["p_memsz"],
                             part["p_flags"], data))
        if not any(segment[-1] for segment in segments):
            raise ValueError(f"{path}: no loadable data")
        return elf.header["e_entry"], segments


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--sdk", action="store_true", help="include the independent link and both images")
    args = parser.parse_args()
    files = ["component.elf", "probe.elf", "layout.elf", "matches.json"]
    if args.sdk:
        files.extend(["application.elf", "layout.bin", "application.bin"])

    different = []
    for name in files:
        read = load_image if name.endswith(".elf") else Path.read_bytes
        if read(args.baseline / name) != read(args.candidate / name):
            different.append(name)
            print(f"{name}: different")
        else:
            print(f"{name}: identical")
    if different:
        raise SystemExit(f"{len(different)} of {len(files)} build products differ")


if __name__ == "__main__":
    main()
