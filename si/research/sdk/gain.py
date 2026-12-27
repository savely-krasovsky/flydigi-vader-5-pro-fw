"""Compare AC63 gain tables and AGC register settings with SI 3.6.0.5."""

import argparse
import hashlib
import re
import struct
from pathlib import Path

from abi import DEFAULT, archive_history, modules
from compare import SHA256

TABLE = 0x1E166C0 - 0x1E000C0
ROWS = 64


def probe(ir, base):
    """Keep the table comparison independent of the four hardware writes."""
    table = re.search(r"^@agc_tlb = [^\n]*?constant \[64 x i64\] \[(.*?)\]", ir, re.M)
    if not table:
        return None
    entries = re.findall(r"i64 (-?\d+)", table[1])
    if len(entries) != ROWS:
        raise ValueError("Incomplete AGC table")
    data = struct.pack("<64Q", *(int(x) & 0xffffffffffffffff for x in entries))

    setup = re.search(r"^define [^\n]*@btagc_init\(.*?^}", ir, re.M | re.S)
    if not setup:
        raise ValueError("Missing AGC setup")
    stores = re.findall(r"store volatile i32 (-?\d+), i32\* inttoptr \(i32 (\d+) to i32\*\)",
                        setup[0])
    registers = [(int(addr), int(value) & 0xffffffff) for value, addr in stores
                 if base <= int(addr) < base+16]
    if [addr for addr, _ in registers] != list(range(base, base+16, 4)):
        raise ValueError("Expected four consecutive AGC register writes")
    return data, [value for _, value in registers]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("--tools", type=Path,
                        default=DEFAULT / "toolchain/jieli-linux-toolchains-20260730.1/pi32v2")
    parser.add_argument("--ref", type=Path, default=DEFAULT / "si/app.bin")
    args = parser.parse_args()
    application = args.ref.read_bytes()
    if hashlib.sha256(application).hexdigest() != SHA256:
        parser.error("Expected the SI 3.6.0.5 application")
    reference = application[TABLE:TABLE+8*ROWS]
    print("Path Blob EqualBytes Control Threshold Attack Release")
    for path, blob in archive_history(args.sdk, "btctrler.a"):
        ir, = modules(args.sdk, args.tools, blob, ("btagc",))
        result = probe(ir or "", 0xefd80 if "bd29" in Path(path).parts else 0x1cfd80)
        if result is None:
            print(path, blob, "-", "-", "-", "-", "-")
            continue
        program, registers = result
        print(path, blob, sum(a == b for a, b in zip(reference, program)), *map(hex, registers))
