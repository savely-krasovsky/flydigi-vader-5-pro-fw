"""Check the representation of a two-state byte on the PI32v2 R3 compiler."""

import os
import re
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
TOOLS = Path(os.environ.get("F5_TOOLS", HERE.parents[2] / "work/toolchain"))
CC = Path(os.environ.get("PI32_CLANG", TOOLS / "jieli-linux-toolchains-20260730.1/pi32v2/bin/clang"))


def compile_flags(*options):
    return subprocess.check_output([
        CC, "-target", "pi32v2", "-mcpu=r3", "-std=c11", "-Oz", "-ffreestanding",
        "-fno-common", "-isystem", CC.parent.parent / "include", *options, "-S",
        HERE / "usb_flags.c", "-o", "-"
    ], text=True)


def check(volatile):
    options = ["-DVOLATILE_LINK"] if volatile else []
    ir = compile_flags(*options, "-emit-llvm")
    asm = compile_flags(*options)
    link = next(line for line in ir.splitlines() if line.startswith("@detached ="))
    report = asm.split("\nsubmit_report:")[1].split(".Lfunc_end")[0]
    print(link)
    print(report)
    if volatile:
        assert "global i8 1, align 1" in link
        assert "load volatile i8, i8* @detached" in ir
        assert "^=" not in report
    else:
        assert "global i1 false, align 4" in link
        assert "store i1 true, i1* @detached" in ir
        assert "store i1 false, i1* @detached" in ir
        assert re.search(r"\.set\s+detached, \.L_MergedGlobals\+4\b", asm)
        assert re.search(r"\.size\s+detached, 4\b", asm)
        assert re.search(r"b\[r\d+\+4\].*?\^= 1\s+if .*?& 0x1", report, re.S)


if __name__ == "__main__":
    check(volatile=False)
    check(volatile=True)
