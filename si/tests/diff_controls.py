"""Run individual stages of the original gamepad loop between instruction boundaries."""

from itertools import product
from random import Random

from board import CONTROLLER
from diff_track import BUTTONS, MAPPING, STATE, TRACKS, TrackPair
from machine import RETURN, require

CONTROLS, MOTION, TICK, OUTPUT = 0x1E08E78, 0x1E094FC, 0x1E09B6E, 0x1E0A438
INPUT = CONTROLLER + 708
CHORDS = CONTROLLER + 1248


class FramePair(TrackPair):
    def __init__(self, elf, app, start, end, name):
        super().__init__(elf, app)
        self.start, self.name = start, name
        self.factory.hook(end, lambda *_: self.factory.cpu.set_reg("rets", RETURN))

    def tick(self):
        # The application keeps its controller pointer in r9 for the whole loop.
        self.factory.cpu.set_reg(9, CONTROLLER)
        self.call(self.name, self.start, budget=75000)


def compare(elf, app):
    rng = Random(CONTROLS)
    pair = FramePair(elf, app, CONTROLS, MOTION, "mapping_controls")
    for left, right, blocking in product((10, 13, 14, 255), (10, 13, 14, 255),
                                          (10, 20, 21, 22, 23, 40, 41, 42, 255)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(MAPPING, b"\xff"*900)
            cpu.store(STATE, bytes(148))
            cpu.store(CHORDS, b"\xff"*36)
            cpu.write(MAPPING+16, "B", left)
            cpu.write(MAPPING+25, "B", right)
            cpu.write(TRACKS, "BBBB", 1, 0, 240, blocking)
            cpu.write(TRACKS+14, "BB", 2, 7)
            for i in range(8):
                cpu.write(BUTTONS+4*i, "BBBB", 64+i, 1, 10*i, 30*i)
        for x, y in ((0, 128), (128, 0), (255, 128), (128, 255), (128, 128), (60, 65)):
            for cpu in pair.both:
                cpu.write(INPUT, "IBBBB", 0, x, y, y, x)
            pair.tick()

    for keep, active in product((0, 1, 2, 3), (0, 1, 2)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(MAPPING, b"\xff"*900)
            cpu.store(STATE, bytes(148))
            cpu.store(CONTROLLER+1088, bytes(32))
            cpu.store(CHORDS, b"\xff"*36)
            cpu.write(CHORDS, "BBB", 6 | ((keep & 1) << 7), 14 | ((keep & 2) << 6), active)
            for i, key in enumerate((6, 14, 32, 13)):
                cpu.write(BUTTONS+4*i, "BBBB", key, 1, i, i)
        for buttons in (0, 64, 64, 64, 64, 0x4040, 0x4040, 0x4000, 0, 0x4040, 64, 0, 0x2000):
            for cpu in pair.both:
                cpu.write(INPUT, "I", buttons)
            pair.tick()
    for _ in range(200):
        pair.initialize(rng)
        axes = rng.choice((10, 14)), rng.choice((10, 13, 14))
        for cpu in pair.both:
            cpu.store(MAPPING, b"\xff"*900)
            cpu.write(MAPPING+16, "B8xB", *axes)
        pair.tick()
        require(pair.factory.read(STATE+135, "B") == (0,), "New frame uses live buttons")
    return pair.results()


def compare_motion(elf, app):
    pair = FramePair(elf, app, MOTION, TICK, "mapping_motion")
    rng = Random(MOTION)
    for kind, left, right, existing, pressed in product(
            (11, 15, 34, 255), (10, 11), (10, 11, 14), (11, 21, 31, 34, 255), (0, 1)):
        for _ in range(6):
            pair.initialize(rng)
            source = rng.choice((0, 13, 22, 28))
            lock = rng.choice((0, 0, 1, 2))
            toggle = rng.randrange(2)
            levels = rng.choice((0, 127)), rng.choice((0, 1, 80, 99, 127)), rng.choice((0, 80))
            delay = rng.choice((0, 0, 1, 3))
            held = rng.choice((0, 0, 0, 1))
            binding = rng.randrange(15)
            row = binding if kind != 255 else 255
            threshold = rng.randrange(2)
            for cpu in pair.both:
                cpu.write(MAPPING+16, "B8xB7xBB", left, right, threshold, left)
                cpu.write(MAPPING+43+8*binding, "BB", source, kind)
                cpu.write(STATE, "I", pressed << source)
                cpu.write(STATE+19, "3b", *levels)
                cpu.write(STATE+30, "BB", delay, held)
                cpu.write(STATE+39, "7B", 255, row, 255, 255, 255, 255, toggle)
                cpu.write(STATE+70, "B", lock)
                cpu.write(STATE+135, "B", 0)
                cpu.write(TRACKS+2, "BB", source, existing)
            pair.tick()
    return pair.results()
