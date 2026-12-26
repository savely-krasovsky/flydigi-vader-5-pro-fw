"""Follow repeated and suppressed contact reports for all four orientations."""

from itertools import product
from random import Random

from board import INPUT
from diff_track import MAPPING, STATE, TRACKS, TrackPair
from machine import require


def compare(elf, app):
    rng = Random(0x1E08232)
    pair = TrackPair(elf, app)
    pair.windows += ((INPUT-4, 32),)

    def report(mode):
        return pair.call("flashplay_contacts", 0x1E08232, INPUT, mode, result=True)

    for orientation, mode in product((0, 1, 2, 3, 4, 255), (0, 1, 2)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.write(MAPPING+15, "B", orientation)
            cpu.store(INPUT-4, b"\x96"*32)
            cpu.store(STATE+77, bytes(36))
            for i in range(6):
                cpu.write(TRACKS+i*36, "BBBBHH", 1, 1, i, 32 if i < 3 else 36, 200, 600)
        for tick in range(7):
            count = report(mode)
            require(count == (3 if tick < 6 else 0), "Three reports for each group")
            if tick < 6:
                first = 0 if tick < 3 else 3
                x, y = {0: (3795, 100), 2: (300, 3995), 3: (3995, 3795)}.get(orientation, (100, 300))
                require(pair.factory.read(INPUT, "BHH") == (4*first+3, x, y), "Contact identity and rotation")
        for cpu in pair.both:
            cpu.write(TRACKS, "BB", 0, 1)
        require(report(mode) == 1 and pair.factory.read(INPUT, "BHH") == (0, x, y),
                "Release keeps the last coordinates")

    for case in range(210):
        pair.initialize(rng)
        for i in range(6):
            active = rng.choice((0, 1, 1, 2))
            kind = rng.choice((1, 30, 32, 33, 34, 36, 255))
            for cpu in pair.both:
                cpu.write(MAPPING+15, "B", case%5)
                cpu.write(TRACKS+36*i, "BBBB", active, 1, i, kind)
                cpu.write(STATE+107+i, "B", i % 2)
        for mode in (0, 1, 1, 1, 2, 0):
            report(mode)
    return pair.results()
