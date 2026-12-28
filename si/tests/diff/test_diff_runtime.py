"""Call the R3 archive code directly, including entries normally shadowed by mask ROM."""

import math
import operator
import struct
from collections import Counter
from itertools import product

from addresses import at
from machine import Machine, require

BUFFER = 0x18000
LIBC = at("abs")
# The public names of these entries belong to the mask ROM.
MEMCMP, MEMMOVE, MEMSET = 0x1E13A02, at("memmove"), 0x1E13AFC
STRCHR, STRCMP, STRCPY, STRLEN = at("strchr"), 0x1E13B3C, 0x1E13BDC, 0x1E13C4A


def memory(cpu, base):
    # The public memcpy, memset and string symbols point into ROM. The
    # linker retains the complete contiguous flash archive starting at abs.
    def call(entry, *args):
        return cpu.call(base + (entry - LIBC), *args)

    counts = Counter()
    for value in (-2147483647, -1, 0, 1, 2147483647):
        require(call(LIBC, value & 0xffffffff) == abs(value), "Integer magnitude")
        counts["abs"] += 1

    original = bytes(range(128))
    for n, src, dst in product((0, 1, 3, 4, 7, 8, 16, 31, 33, 71), range(4, 8), range(1, 10)):
        cpu.store(BUFFER, original)
        result = call(MEMMOVE, BUFFER + dst, BUFFER + src, n)
        expected = original[:dst] + original[src:src+n] + original[dst+n:]
        require(result == BUFFER + dst and cpu.load(BUFFER, 128) == expected,
                f"Overlapping copy of {n} bytes from {src} to {dst}")
        counts["memmove"] += 1

    for n, src, dst in product((0, 1, 2, 3, 4, 5, 12, 33, 64), range(4), range(4)):
        left, right = BUFFER + src, BUFFER + 128 + dst
        data = bytes(range(128, 128+n)) + b"\0"
        cpu.store(left, data)
        cpu.store(right-1, b"\xee" * (n+3))
        require(call(STRCPY, right, left) == right, "String destination")
        require(cpu.load(right-1, n+3) == b"\xee" + data + b"\xee", "String copy bounds")
        require(call(STRLEN, right) == n and call(STRCHR, right, 0) == right + n, "Terminator")
        require(call(STRCHR, right, 128) == (right if n else 0), "High byte")
        require(call(STRCMP, left, right) == call(MEMCMP, left, right, n+1) == 0, "Equal strings")
        cpu.store(right+n, b"\xff\0")
        require(call(STRCMP, left, right) >> 31 and call(MEMCMP, left, right, n+1) >> 31,
                "Unsigned byte comparisons")
        require(call(MEMSET, right, 0x1aa, n) == right, "Fill destination")
        require(cpu.load(right-1, n+2) == b"\xee" + b"\xaa"*n + b"\xff", "Fill bounds")
        counts["flash strings and fill"] += 1
    return counts


def words(value):
    return struct.unpack("<2I", struct.pack("<d", value))


def test_runtime(elf, app):
    factory, rebuilt = Machine(app=app), Machine(elf=elf)
    counts = memory(factory, LIBC)
    require(memory(rebuilt, rebuilt.symbols["abs"]) == counts, "R3 library cases")

    def check(name, expected, *args):
        results = []
        for cpu in (factory, rebuilt):
            cpu.call(name, *args)
            results.append(tuple(cpu.cpu.r[:len(expected)]))
        require(results[0] == results[1] == expected, f"{name}{args} returned {results}")
        counts[name] += 1

    values = (0.0, -0.0, 1.0, -1.0, 0.1, 1.5, 2.0**-53, 2.0**52, 1e200, 1e308,
              2.0**-1022, 2.0**-1074, -2.0**-1032, math.inf, -math.inf)
    for name, op in (("__adddf3", operator.add), ("__subdf3", operator.sub),
                     ("__muldf3", operator.mul)):
        for a, b in product(values, repeat=2):
            result = op(a, b)
            # Invalid arithmetic returns the positive quiet NaN, even
            # where the host FPU produces a negative one.
            expected = math.nan if math.isnan(result) else result
            check(name, words(expected), *words(a), *words(b))
        if op != operator.sub:
            for a, b in ((math.nan, 1.0), (1.0, math.nan)):
                check(name, words(math.nan), *words(a), *words(b))

    for value in (-2147483648, -1, 0, 1, 2147483647, 2147483648, 4294967295):
        if value < 2**31:
            check("__floatsidf", words(value), value & 0xffffffff)
        if value >= 0:
            check("__floatunsidf", words(value), value)
    for value in (-2.0**31, -3.75, -0.0, 0.0, 0.99, 1.25, 2147483647.5, 4294967295.75):
        expected = (int(value) & 0xffffffff,)
        if value < 2**31:
            check("__fixdfsi", expected, *words(value))
        if value >= 0:
            check("__fixunsdfsi", expected, *words(value))

    # This is the R3 helper's saturation behavior for large exponents,
    # outside the range of values portable C can convert to int32_t.
    for value in (2.0**32, math.inf):
        check("__fixdfsi", (0x7fffffff,), *words(value))
        check("__fixdfsi", (0x80000000,), *words(-value))
    return counts, factory.coverage()
