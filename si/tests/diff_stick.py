"""Stick warmup, adaptive endpoints and the Main-supplied report values."""

import itertools
import random

from board import CONTROLLER
from diff_kernel import KernelPair
from machine import RETURN, require

HISTORY = CONTROLLER+1152
AXES = CONTROLLER+650
MAIN = CONTROLLER+945


def normalized(value):
    if value <= 2912:
        return 0
    if value >= 5280:
        return 65535
    distance = max(0, abs(value - 4096) - 160)
    magnitude = distance * 32767 // (1184 - 160)
    return 32768 + (magnitude if value > 4096 else -magnitude)


def sample_in_flight(device, value):
    """Observe local calibration before each axis is replaced by a Main byte."""
    getters = tuple(device.symbols.get("sample_" + name, address) for name, address in
                    (("lx", 0x1E04740), ("ly", 0x1E04754), ("rx", 0x1E0476C), ("ry", 0x1E04780)))
    c = device.cpu
    for address in getters:
        c.add_breakpoint(address)
    c.pc = device.symbols.get("stick_update", 0x1E04ED8)
    c.set_reg("sp", device.call_stack)
    c.set_reg("rets", RETURN)
    device.terminated = False
    local = normalized(value)
    vertical = 65535 - local if local != 32768 else local
    axes = [local, vertical, local, vertical]
    for i, address in enumerate(getters):
        device.resume(c.pc, 5000, getters)
        require(c.pc == address, "Main axis order")
        require(device.read(AXES, "4H") == tuple(axes), f"Intermediate axes at {value}/{i}")
        # Simulate the receive IRQ replacing the frame at each getter.
        sample = (0, 1, 127, 255)[i]
        device.store(MAIN, bytes([sample])*4)
        axes[i] = (255 - sample if i % 2 else sample) * 257
    device.resume(c.pc, 5000)
    for address in getters:
        c.del_breakpoint(address)
    require(device.read(AXES, "4H") == tuple(axes), "Mixed Main sample")
    require(device.read(CONTROLLER+17, "4B") == (0, 254, 127, 0), "High axis bytes")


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
    boundaries = (2400, 2912, 3936, 4256, 5280, 5792)
    for valid, boundary, delta in itertools.product((0, 1), boundaries, (-1, 0, 1)):
        value = boundary + delta
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(1200))
            cpu.write(CONTROLLER+14, "BBB", 32, valid, 0)
            # The local sampler overwrites slot zero with 1024.
            cpu.write(HISTORY, "16h", *([0, 4*value - 1024, 0, 0]*4))
            cpu.write(AXES+8, "12H", *([4096]*4 + [2912]*4 + [5280]*4))
            sample_in_flight(cpu, value)
        pair.check("stick calibration before Main")
    return pair.results()
