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
    for spec, value, digits in (("lld", 0x80000000, 11), ("llu", 0xffffffff, 10)):
        for high in (0, 1, 0xffffffff):
            require(length(f"%u:%{spec}:%u", 17, value, high, 490) == digits + 7,
                    "Unaligned double-word between two integers")
    for width in (1, 5, 6, 10, 48):
        for flag in ("", "-", "0"):
            require(length(f"%{flag}{width}s", STRING) == max(5, width), "String padding")
            require(length(f"%{flag}{width}d", -756 & 0xffffffff) == max(4, width),
                    "Signed padding includes the minus sign")
    require(length("%c:%c", 0, 0x141) == 2, "Zero character consumes a slot but prints nothing")
    require(length("%.*s/%u", 0, STRING, 909) == 9, "Dynamic precision advances the arguments")
    require(length("%4294967304s", STRING) == 8, "Width wraps to one word")
    require(length("%%:%q:%u", 13) == 5, "Unknown specifier leaves the argument untouched")
    require(length("%s", 0) == 6, "Null placeholder")
    require(length("%.*s", 2, STRING) == 5, "Precision consumed but ignored")
    require(length("%-8s:%03d", STRING, 7) == 12, "Field widths")
    require(length("end%") == 3, "Trailing percent")
    require(pair.call("perror", 0x1E2CAB2, STRING, result=True) == 0, "Error logging disabled")
    return pair.results()
