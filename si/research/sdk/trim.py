"""Report the BR23 RF calibration record used by each pinned AC63 release."""

import argparse
import re
from pathlib import Path

from abi import DEFAULT, RELEASES, modules


def trim_record(ir):
    """Measure the storage calls and both directions of the two block copies."""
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
    copies = re.findall(r"@llvm\.memcpy[^\n]*?@(trim_info|ldo_trim_res)\b[^\n]*?, "
                        r"i32 (\d+), i32 \d+, i1 false\)", body)
    if ([name for name, _ in copies] != ["trim_info", "ldo_trim_res"] * 2 or
            copies[:2] != copies[2:]):
        raise ValueError("Different calibration copy sizes")
    sizes = dict(copies)
    analog, ldo = int(sizes["trim_info"]), int(sizes["ldo_trim_res"])
    if analog + ldo != int(length):
        raise ValueError("Incomplete calibration payload")
    return int(key), int(length), analog, ldo


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("--tools", type=Path,
                        default=DEFAULT / "toolchain/jieli-linux-toolchains-20260730.1/pi32v2")
    args = parser.parse_args()
    print("Release Record Bytes Analog LDO")
    for release, commit in RELEASES.items():
        folder = "cpu/br23/liba" if release.startswith("2.") else "include_lib/liba/br23"
        ir, = modules(args.sdk, args.tools, f"{commit}:{folder}/btctrler.a", ("analog",))
        print(release, *trim_record(ir or ""))
