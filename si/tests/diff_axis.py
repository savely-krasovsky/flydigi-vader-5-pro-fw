"""Check radial rescaling, direction gates and Flashplay source selection."""

from itertools import product
from random import Random

from board import CONTROLLER, INPUT
from diff_track import STATE, TRACKS, TrackPair
from machine import require


def compare(elf, app):
    rng = Random(0x1E07964)
    pair = TrackPair(elf, app)
    pair.windows += ((INPUT, 8),)
    pair.initialize(rng)
    values = (-128, -127, -116, -115, -114, -28, -27, -1, 0, 1, 26, 27, 28, 114, 115, 116, 127)
    for x, y in product(values, repeat=2):
        args = x & 0xffffffff, y & 0xffffffff
        pair.call("axis_magnitude", 0x1E07964, *args, result=True)
        pair.call("axis_direction", 0x1E07B46, *args, result=True)
        index = rng.randrange(3)
        for cpu in pair.both:
            cpu.write(STATE+4+index, "b", x)
            cpu.write(STATE+7+index, "b", y)
        level = pair.call("axis_normalize", 0x1E079CC, index, result=True)
        require(level <= 127, "Filtered stick travel")
    for x in (-32768, -129, -128, -127, -126, -1, 0, 1, 126, 127, 128, 129, 32767):
        pair.call("axis_clamp", 0x1E079B8, x & 0xffffffff, result=True)
    for x, y in product((-32768, -8191, 0, 255, 32767), repeat=2):
        pair.call("axis_magnitude", 0x1E07964, x & 0xffffffff, y & 0xffffffff, result=True)
    for value in (-32768, *range(-1, 182), 255, 256, 1023, 32767):
        for cpu in pair.both:
            cpu.write(INPUT, "hh", min(32767, 2-value), min(32767, value+1))
        pair.call("axis_curve", 0x1E07C70, INPUT, INPUT+2, value & 0xffffffff)
    for ticks, value in product((*range(-1, 7), 255), (-1, 0, 1, 2, 3, 16, 17, 48, 49, 127, 128)):
        for cpu in pair.both:
            cpu.write(INPUT, "bb", -128, 127)
        pair.call("axis_limit", 0x1E07CAC, ticks & 0xffffffff, value & 0xffffffff,
                  INPUT, INPUT+1, result=True)
    for ticks, value in product((1, 2, 3, 4), (127, 255, 32767)):
        for cpu in pair.both:
            cpu.write(INPUT, "b", -128)
        pair.call("axis_limit", 0x1E07CAC, ticks, value, INPUT, INPUT, result=True)
        limit = (0, 2, 16, 48, 127)[ticks]
        require(pair.factory.read(INPUT, "b") == (-(128*limit//value),),
                "Aliased coordinates are scaled once")
    for x, y in product((-32768, -1, 0, 1, 8187, 8188, 8189, 32767), repeat=2):
        index = rng.randrange(6)
        for cpu in pair.both:
            cpu.write(TRACKS+36*index+4, "hh", x, y)
        pair.call("track_clamp", 0x1E07FC8, index, result=True)

    for mode in (0, 1, 2):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.write(STATE+135, "B", mode)
            cpu.write(CONTROLLER+7, "BB", 0xa5, 0x5a)
            for i in range(12):
                cpu.write(CONTROLLER+1250+3*i, "B", i%3)
        for source in range(256):
            if mode == 1:
                pair.call("mapping_bank", 0x1E07B74, source, result=True)
            signed = source if source < 128 else source-256
            pair.call("mapping_active", 0x1E07BBA, signed & 0xffffffff, result=True)
    # Each 32-bit bank has its own bit zero. The signed API rejects
    # negative sources even when the low seven bits name an active bank bit.
    for cpu in pair.both:
        cpu.write(STATE+135, "B", 1)
        cpu.write(STATE+48, "4I", 1, 2, 4, 8)
    for source in (0, 1, 31, 32, 33, 63, 64, 66, 95, 96, 99, 127, 128, 161, 194, 227, 255):
        signed = source if source < 128 else source-256
        actual = pair.call("mapping_active", 0x1E07BBA, signed & 0xffffffff, result=True)
        require(actual == (source in (0, 33, 66, 99)), "Input bank bit")

    for bit, source in product(range(8), range(64, 72)):
        mask = 1 << bit
        for cpu in pair.both:
            cpu.write(STATE+135, "B", 0)
            cpu.write(CONTROLLER+7, "BB", mask & 15, mask & 240)
        active = pair.call("mapping_active", 0x1E07BBA, source, result=True)
        require(active == (source == 64+bit), "Stick direction bit")
    return pair.results()


if __name__ == "__main__":
    import sys
    from machine import reference

    pair = TrackPair(sys.argv[1], reference(sys.argv[2]))
    pair.initialize(Random(0x1E079CC))
    directions = set()
    for x, y in product(range(-128, 128), repeat=2):
        direction = pair.call("axis_direction", 0x1E07B46, x & 0xffffffff, y & 0xffffffff, result=True)
        directions.add(direction)
        for cpu in pair.both:
            cpu.write(STATE+4, "b", x)
            cpu.write(STATE+7, "b", y)
        pair.call("axis_normalize", 0x1E079CC, 0, result=True)
    require(directions == {0, 1, 2, 3}, f"Direction classifier range: {directions}")
    cases, visited = pair.results()
    print(f"Signed stick pairs {dict(cases)}, {len(visited)} instruction bytes visited")
