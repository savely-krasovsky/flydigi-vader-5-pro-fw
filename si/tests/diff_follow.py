"""Compare Flashplay contact movement and the first ticks after a release."""

from itertools import product
from random import Random

from diff_track import MAPPING, STATE, TRACKS, TrackPair
from machine import require


def compare(elf, app):
    rng = Random(0x1E07CF6)
    pair = TrackPair(elf, app)
    levels = (-128, -1, 0, 1, 2, 16, 27, 29, 30, 31, 114, 115, 116, 127)
    ticks = (0, 1, 2, 3, 4, 5, 6, 30, 31, 254, 255, 256)
    for axis, time, level in product(range(3), ticks, levels):
        index = rng.randrange(6)
        track = TRACKS + index*36
        pair.initialize(rng)
        active = rng.choice((0, 1, 1, 2))
        delay = rng.choice((0, 0, 1, 3))
        pulse = rng.choice((0, 1, 6, 7, 10, 12, 13, 255))
        enabled = rng.choice((0, 1, 1, 1, 255))
        mode, button = rng.randrange(2), rng.randrange(2)
        ramp = rng.choice((0, 1, 2, 5, 255))
        threshold = rng.choice((0, 30, 115))
        followed = rng.randrange(2)
        modifier = rng.choice((0, 1, 255))
        for cpu in pair.both:
            cpu.write(MAPPING+16+axis*9+5, "BBBB", ramp, mode, 0, threshold)
            cpu.write(STATE, "I", button)
            cpu.write(STATE+48, "I", button ^ 1)
            cpu.write(STATE+76, "B", modifier)
            cpu.write(STATE+135, "B", mode)
            cpu.write(STATE+142, "B", pulse)
            cpu.write(STATE+22+axis, "B", enabled)
            cpu.write(STATE+19+axis, "b", level)
            cpu.write(track, "B", active)
            cpu.write(track+20, "HB", time, delay)
            cpu.write(track+28, "B", followed)
        pair.call("track_follow", 0x1E07CF6, index, axis)
        pair.call("track_ease", 0x1E07EAC, index, axis)
    for kind, invert, time, down, level in product((23, 24), (0, 1, 2), ticks, (0, 1), levels):
        axis, index = rng.randrange(3), rng.randrange(6)
        track = TRACKS + index*36
        pair.initialize(rng)
        threshold = rng.choice((0, 1, 30, 75, 120, 122, 255))
        engaged = rng.choice((0, 0, 0, 1, 2))
        direction = rng.choice((10, 14))
        gate, mode = rng.randrange(2), rng.randrange(2)
        aux = rng.randrange(4)
        mask = down | (2 << aux)
        delay = int(time == 1 and level == 31)
        for cpu in pair.both:
            cpu.write(MAPPING+16+axis*9, "B", direction)
            cpu.write(MAPPING+16+axis*9+8, "B", gate)
            cpu.write(STATE+48*mode, "I", mask)
            cpu.write(STATE+135, "BBBBBBB", mode, 1, 10, 2, 128, 3, 255)
            cpu.write(STATE+10+axis, "b", level)
            cpu.write(STATE+19+axis, "b", level)
            cpu.write(track+2, "BB", 0, kind)
            cpu.write(track+15, "B", threshold)
            cpu.write(track+20, "HBB", time, delay, engaged)
            cpu.write(track+27, "b", level)
        pair.call("track_trigger", 0x1E08012, index, invert, axis)
        if not down and not delay and (time > 5 or level < 30):
            require(pair.factory.read(track, "BBBB") == (0, 1, 255, 255), "End of motion")
    return pair.results()
