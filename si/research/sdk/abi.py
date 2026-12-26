"""Read controller ABI metadata from unmodified AC63 archives."""

import argparse
import re
import subprocess
import tempfile
from pathlib import Path

from build import DEFAULT, RELEASES

FIELDS = (("bredr_tx_bulk", "len"), ("bredr_rx_bulk", "entry"),
          ("lmp_connection", "link"), ("link_connection", "frame"))


def metadata(text):
    records = dict(re.findall(r"^(!\d+) = (.+)$", text, re.MULTILINE))

    def attribute(record, name, default=None):
        match = re.search(r'\b' + name + r': "?([^",)]+)', record)
        return match[1] if match else default

    def byte(value):
        if value is None or int(value) % 8:
            raise ValueError(f"Expected a whole byte count, got {value} bits")
        return int(value) // 8

    for structure, member in FIELDS:
        definitions = set()
        for record in records.values():
            if ("DICompositeType(tag: DW_TAG_structure_type" not in record or
                    attribute(record, "name") != structure):
                continue
            members = records.get(attribute(record, "elements"), "")
            for index in re.findall(r"!\d+", members):
                field = records[index]
                if attribute(field, "name") == member:
                    definitions.add((byte(attribute(record, "size")),
                                     byte(attribute(field, "offset", 0))))
        if len(definitions) != 1:
            raise ValueError(f"Missing or ambiguous {structure}.{member} in debug metadata")
        yield definitions.pop()


def inspect(repo, tools, version, revision):
    folder = "cpu/br23/liba" if version.startswith("2.") else "include_lib/liba/br23"
    with tempfile.TemporaryDirectory() as directory:
        archive = Path(directory) / "btctrler.a"
        with archive.open("wb") as dest:
            subprocess.run(["git", "-C", repo, "show", f"{revision}:{folder}/btctrler.a"],
                           stdout=dest, check=True)
        ar = tools / "bin/ar"
        members = subprocess.check_output([ar, "t", archive], text=True).splitlines()
        name, = [m for m in members if m in ("lmp.o", "lmp.c.o")]
        module = subprocess.check_output([ar, "p", archive, name])
        ir = subprocess.check_output([tools / "bin/clang", "-target", "pi32v2", "-mcpu=r3",
                                      "-S", "-emit-llvm", "-x", "ir", "-", "-o", "-"],
                                     input=module)
    return tuple(metadata(ir.decode()))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("--tools", type=Path,
                        default=DEFAULT / "toolchain/jieli-linux-toolchains-20260730.1/pi32v2")
    args = parser.parse_args()
    print("Release    TX/len RX/entry LMP/link RF/frame")
    for release, commit in RELEASES.items():
        fields = inspect(args.sdk, args.tools, release, commit)
        print(f"{release:7}", *(f"{size:4}/{offset:<3}" for size, offset in fields))
