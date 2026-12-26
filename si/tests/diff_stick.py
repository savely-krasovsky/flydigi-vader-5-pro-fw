"""Stick warmup, adaptive endpoints and the Main-supplied report values."""

import itertools
import random

from board import CONTROLLER
from diff_kernel import KernelPair
from machine import require

HISTORY = CONTROLLER+1152
AXES = CONTROLLER+650
MAIN = CONTROLLER+945


def compare(elf, app):
    rng = random.Random(0x1E04ED8)
    pair = KernelPair(elf, app, ((CONTROLLER, 1200),))
    for samples in ((-32768,)*4, (32767,)*4, (-1, 0, 0, 0), (-4, -2, -1, 0), (4, 3, 2, 0)):
        for cpu in pair.both:
            cpu.write(HISTORY, "4h", *samples)
        pair.call("stick_average", 0x1E04E62, HISTORY, result=True)

    for index in range(4):
        state = rng.randbytes(1200)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(CONTROLLER+16, "B", index)
        pair.call("stick_filter", 0x1E04E7E)
        for axis, sample in enumerate(pair.factory.read(AXES, "4H")):
            history = pair.factory.read(HISTORY+axis*8, "4h")
            require(history[index] == 1024 and sample == (int(sum(history)/4) & 65535),
                    "Signed four-sample average")

    for count, valid, value in itertools.product((0, 31, 32, 255), (0, 1),
                                                  (-32768, 0, 1024, 4096, 8000, 32767)):
        state = rng.randbytes(1200)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(CONTROLLER+14, "BBB", count, valid, 2)
            cpu.write(HISTORY, "16h", *([value]*16))
            cpu.write(AXES+8, "12H", *([4096]*4 + [2912]*4 + [5280]*4))
        for step in range(5):
            inputs = rng.randbytes(4)
            for cpu in pair.both:
                cpu.store(MAIN, inputs)
            pair.call("stick_update", 0x1E04ED8)
            warming = count + step < 32
            output = bytes((inputs[0], 255-inputs[1], inputs[2], 255-inputs[3]))
            require(pair.factory.load(CONTROLLER+17, 4) == (b"\x80"*4 if warming else output),
                    "Neutral during warmup, then Main with vertical axes inverted")
            require(pair.factory.read(AXES, "4H") ==
                    ((32768,)*4 if warming else tuple(v*257 for v in output)), "Full resolution")
    return pair.results()
