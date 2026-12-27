"""Compare RF calibration storage and stack requirements in AC63 controller archives."""

import argparse
import re
from pathlib import Path

from abi import DEFAULT, RELEASES, archive_history, modules


def trim_mode(ir):
    """Identify the staging buffer and the read and write lengths."""
    function = re.search(r"^define [^\n]*@set_bt_trim_mode\(.*?^}", ir, re.M | re.S)
    if not function:
        raise ValueError("Missing set_bt_trim_mode")
    body = function[0]
    requests = re.findall(r"@syscfg_(read|write)\(i16 zeroext (\d+), [^,]+, i16 zeroext (\d+)\)",
                          body)
    if len(requests) != 2 or [op for op, _, _ in requests] != ["read", "write"]:
        raise ValueError("Expected a calibration read and write")
    _, key, length = requests[0]
    if requests[1][1:] != (key, length):
        raise ValueError("Different calibration read and write requests")
    buffers = re.findall(r"alloca \[(\d+) x i8\]", body)
    if len(buffers) != 1 or int(buffers[0]) < int(length):
        raise ValueError("Expected one calibration buffer")
    return body, int(key), int(length), int(buffers[0])


def trim_record(ir):
    """Measure the two BR23 block copies in both directions."""
    body, key, length, _ = trim_mode(ir)
    copies = re.findall(r"@llvm\.memcpy[^\n]*?@(trim_info|ldo_trim_res)\b[^\n]*?, "
                        r"i32 (\d+), i32 \d+, i1 false\)", body)
    if ([name for name, _ in copies] != ["trim_info", "ldo_trim_res"] * 2 or
            copies[:2] != copies[2:]):
        raise ValueError("Different calibration copy sizes")
    sizes = dict(copies)
    analog, ldo = int(sizes["trim_info"]), int(sizes["ldo_trim_res"])
    if analog + ldo != length:
        raise ValueError("Incomplete calibration payload")
    return key, length, analog, ldo


def history(repo, tools):
    print("Path Blob Record Bytes Buffer CRC16")
    for path, blob in archive_history(repo, "btctrler.a"):
        ir, = modules(repo, tools, blob, ("analog",))
        body, key, length, capacity = trim_mode(ir or "")
        checks = re.findall(r"@CRC16\([^\n]*, i32 (\d+)\)", body)
        print(path, blob, key, length, capacity, ",".join(checks) or "-")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("--tools", type=Path,
                        default=DEFAULT / "toolchain/jieli-linux-toolchains-20260730.1/pi32v2")
    parser.add_argument("--history", action="store_true",
                        help="scan every controller archive in the pinned AC63 history")
    args = parser.parse_args()
    if args.history:
        history(args.sdk, args.tools)
        raise SystemExit
    print("Release Record Bytes Analog LDO")
    for release, commit in RELEASES.items():
        folder = "cpu/br23/liba" if release.startswith("2.") else "include_lib/liba/br23"
        ir, = modules(args.sdk, args.tools, f"{commit}:{folder}/btctrler.a", ("analog",))
        print(release, *trim_record(ir or ""))
