"""BR23 diagnostic formatting with the serial output disabled."""

from itertools import product

from diff_kernel import KernelPair
from machine import require

FORMAT, ARGS, STRING = 0x18000, 0x18080, 0x18100


def compare(elf, app):
    pair = KernelPair(elf, app, ((FORMAT, 272),))
    for cpu in pair.both:
        cpu.store(STRING, b"board\0")

    def length(fmt, *args):
        for cpu in pair.both:
            cpu.store(FORMAT, fmt.encode()+bytes(3))
            cpu.write(ARGS, "4I", *args, *([0]*(4-len(args))))
        return pair.call("vprintf", 0x1E2C8CC, FORMAT, ARGS, result=True)

    for spec, width, value in product(("u", "d", "x", "X", "p", "ld", "lu", "lx", "LX", "c"),
                                      ("", "01", "08", "12", "-12", "4.2"),
                                      (0, 1, 15, 255, 0x7fffffff, 0x80000000, 0xffffffff)):
        length(f"[%% %{width}{spec}]", value)
    for spec in ("llu", "lld"):
        for high in (0, 1, 0xffffffff):
            require(length(f"%{spec}/%u", 13, high, 890) == 6, "Two words consumed, low word used")
    require(length("%s", 0) == 6, "Null placeholder")
    require(length("%.*s", 2, STRING) == 5, "Precision consumed but ignored")
    require(length("%-8s:%03d", STRING, 7) == 12, "Field widths")
    require(length("end%") == 3, "Trailing percent")
    pair.call("perror", 0x1E2CAB2, STRING, result=True)
    return pair.results()
