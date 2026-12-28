"""Check radial rescaling, direction gates and Flashplay source selection."""

from itertools import product
from random import Random

from board import INPUT, controller
from machine import require
from test_diff_track import TrackPair


def test_axis(elf, app):
    rng = Random(0x1E07964)
    pair = TrackPair(elf, app)
    pair.windows += ((INPUT, 8),)
    pair.initialize(rng)
    values = (-128, -127, -116, -115, -114, -28, -27, -1, 0, 1, 26, 27, 28, 114, 115, 116, 127)
    for x, y in product(values, repeat=2):
        args = x & 0xffffffff, y & 0xffffffff
        pair.call("axis_magnitude", *args, result=True)
        pair.call("axis_direction", *args, result=True)
        index = rng.randrange(3)
        for cpu in pair.both:
            cpu.write(controller(f"mapping.x[{index}]"), "b", x)
            cpu.write(controller(f"mapping.y[{index}]"), "b", y)
        level = pair.call("axis_normalize", index, result=True)
        require(level <= 127, "Filtered stick travel")
    for x in (-32768, -129, -128, -127, -126, -1, 0, 1, 126, 127, 128, 129, 32767):
        pair.call("axis_clamp", x & 0xffffffff, result=True)
    for x, y in product((-32768, -8191, 0, 255, 32767), repeat=2):
        pair.call("axis_magnitude", x & 0xffffffff, y & 0xffffffff, result=True)
    for value in (-32768, *range(-1, 182), 255, 256, 1023, 32767):
        for cpu in pair.both:
            cpu.write(INPUT, "hh", min(32767, 2-value), min(32767, value+1))
        pair.call("axis_curve", INPUT, INPUT+2, value & 0xffffffff)
    for ticks, value in product((*range(-1, 7), 255), (-1, 0, 1, 2, 3, 16, 17, 48, 49, 127, 128)):
        for cpu in pair.both:
            cpu.write(INPUT, "bb", -128, 127)
        pair.call("axis_limit", ticks & 0xffffffff, value & 0xffffffff,
                  INPUT, INPUT+1, result=True)
    for ticks, value in product((1, 2, 3, 4), (127, 255, 32767)):
        for cpu in pair.both:
            cpu.write(INPUT, "b", -128)
        pair.call("axis_limit", ticks, value, INPUT, INPUT, result=True)
        limit = (0, 2, 16, 48, 127)[ticks]
        require(pair.factory.read(INPUT, "b") == (-(128*limit//value),),
                "Aliased coordinates are scaled once")
    for x, y in product((-32768, -1, 0, 1, 8187, 8188, 8189, 32767), repeat=2):
        index = rng.randrange(6)
        for cpu in pair.both:
            cpu.write(controller(f"tracks[{index}].x"), "hh", x, y)
        pair.call("track_clamp", index, result=True)

    for mode in (0, 1, 2):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.write(controller("mapping.use_bank"), "B", mode)
            cpu.write(controller("axis_directions"), "BB", 0xa5, 0x5a)
            for i in range(12):
                cpu.write(controller(f"chords[{i}].active"), "B", i%3)
        for source in range(256):
            if mode == 1:
                pair.call("mapping_bank", source, result=True)
            signed = source if source < 128 else source-256
            pair.call("mapping_active", signed & 0xffffffff, result=True)
    # Each 32-bit bank has its own bit zero. The signed API rejects
    # negative sources even when the low seven bits name an active bank bit.
    for cpu in pair.both:
        cpu.write(controller("mapping.use_bank"), "B", 1)
        cpu.write(controller("mapping.bank"), "4I", 1, 2, 4, 8)
    for source in (0, 1, 31, 32, 33, 63, 64, 66, 95, 96, 99, 127, 128, 161, 194, 227, 255):
        signed = source if source < 128 else source-256
        actual = pair.call("mapping_active", signed & 0xffffffff, result=True)
        require(actual == (source in (0, 33, 66, 99)), "Input bank bit")

    for bit, source in product(range(8), range(64, 72)):
        mask = 1 << bit
        for cpu in pair.both:
            cpu.write(controller("mapping.use_bank"), "B", 0)
            cpu.write(controller("axis_directions"), "BB", mask & 15, mask & 240)
        active = pair.call("mapping_active", source, result=True)
        require(active == (source == 64+bit), "Stick direction bit")
    return pair.results()
