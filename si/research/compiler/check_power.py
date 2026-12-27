"""Compile isolated BR23 clock variants without changing the firmware inputs."""

import os
import subprocess
import tempfile
from pathlib import Path

from elftools.elf.elffile import ELFFile

SI = Path(__file__).resolve().parents[2]
TOOLS = Path(os.environ.get("F5_TOOLS", SI.parent / "work/toolchain"))
CC = Path(os.environ.get("PI32_CLANG", TOOLS / "jieli-linux-toolchains-20260730.1/pi32v2/bin/clang"))
FLAGS = [CC, "-target", "pi32v2", "-mcpu=r3", "-g", "-Oz", "-std=c11", "-ffreestanding",
         "-fno-common", "-fdata-sections", "-ffunction-sections", "-mllvm",
         "-pi32v2-enable-rep-memop", "-I", SI, "-isystem", CC.parent.parent / "include", "-x", "c", "-"]


def probe(label, source, *names):
    with tempfile.TemporaryDirectory() as directory:
        obj = Path(directory) / "clock.o"
        subprocess.run([*FLAGS, "-c", "-o", obj], input=source, text=True, check=True)
        with obj.open("rb") as stream:
            symbols = ELFFile(stream).get_section_by_name(".symtab")
            sizes = [symbols.get_symbol_by_name(name)[0]["st_size"] for name in names]
        print(label, *[f"{name}={size}" for name, size in zip(names, sizes)])
    asm = subprocess.check_output([*FLAGS, "-S", "-o", "-"], input=source, text=True)
    for name in names:
        body = asm.split(f"\n{name}:", 1)[1].split(".Lfunc_end", 1)[0]
        if name == "sleep_clock_set":
            body = body.split("call delay_exponent", 1)[0]
        for line in body.splitlines():
            instruction = line.strip()
            if instruction.startswith(("if (", "goto ")) or any(
                    op in line for op in (" / ", ".l (u)", "umin(", "umax(")):
                print("   ", instruction)


def main():
    sleep = (SI / "driver/sleep_clock.c").read_text()
    if sleep.count("delay_exponent(uint32_t") != 1:
        raise ValueError("Review the current delay_exponent signature before comparing widths")
    for width in (32, 16):
        variant = sleep.replace("delay_exponent(uint32_t", f"delay_exponent(uint{width}_t")
        probe(f"cycles-{width}", variant, "delay_exponent", "sleep_clock_set")

    clock = (SI / "driver/clock_plan.c").read_text()
    operation = "PI32_DIVIDE(ratio, target, hz);"
    if clock.count(operation) != 1:
        raise ValueError("Review the current clock_target implementation before comparing forms")
    probe("one-divider", clock, "clock_target")
    probe("two-dividers", clock.replace(operation, """
    if (target >= hz)
        PI32_DIVIDE(ratio, target, hz);
    else
        PI32_DIVIDE(ratio, hz, target);"""), "clock_target")
    probe("ordered-inputs", clock.replace(operation, """
    unsigned high = target >= hz ? target : hz;
    unsigned low = target >= hz ? hz : target;
    PI32_DIVIDE(ratio, high, low);"""), "clock_target")
    probe("guarded", clock.replace(operation, """
    if (!hz)
        return 0;
    ratio = target >= hz ? target / hz : hz / target;"""), "clock_target")


if __name__ == "__main__":
    main()
