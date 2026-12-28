"""Sweep every value of two fields whose comparisons otherwise sample them."""

from itertools import product
from random import Random

from board import controller
from machine import require
from test_diff_rumble import test_bands as compare_bands
from test_diff_track import TrackPair


def test_stick_positions(elf, app):
    pair = TrackPair(elf, app)
    pair.initialize(Random(0x1E079CC))
    directions = set()
    for x, y in product(range(-128, 128), repeat=2):
        direction = pair.call("axis_direction", x & 0xffffffff, y & 0xffffffff, result=True)
        directions.add(direction)
        for cpu in pair.both:
            cpu.write(controller("mapping.x"), "b", x)
            cpu.write(controller("mapping.y"), "b", y)
        pair.call("axis_normalize", 0, result=True)
    require(directions == {0, 1, 2, 3}, f"Direction classifier range: {directions}")


def test_rumble_fields(elf, app):
    compare_bands(elf, app, exhaustive=True)
