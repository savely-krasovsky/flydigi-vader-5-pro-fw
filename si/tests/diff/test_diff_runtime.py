"""Call the soft floating point code of the R3 compiler library."""

import math
import operator
import struct
from collections import Counter
from itertools import product

from machine import Machine, require


def words(value):
    return struct.unpack("<2I", struct.pack("<d", value))


def test_runtime(elf, app):
    factory, rebuilt = Machine(app=app), Machine(elf=elf)
    counts = Counter()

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
