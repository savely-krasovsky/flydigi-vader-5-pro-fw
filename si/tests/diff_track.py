"""Exercise the six simultaneous contacts of a mapped Flashplay profile."""

from itertools import product
from random import Random

from board import CONTROLLER
from diff_kernel import KernelPair
from diff_mapping import MAPPING, TRACKS
from machine import Machine, require

RANDOM = 0x1DFF040
MOTION = MAPPING + 43
BUTTONS = MAPPING + 163
STEPS = MAPPING + 403
STATE = CONTROLLER + 2988
WINDOWS = ((MAPPING, 900), (CONTROLLER, 6712))


class Profile(Machine):
    def __init__(self, **options):
        super().__init__(**options)
        self.hook(RANDOM, self.adjust)
        self.adjustment = b"\x80\x7f"

    def adjust(self, dst, size, *_):
        require(size in (1, 2), "Motion adjustment length")
        self.events.append(self.adjustment[:size])
        self.store(dst, self.adjustment[:size])
        return 1


class TrackPair(KernelPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, WINDOWS, Profile)

    def check(self, name):
        super().check(name)
        require(self.factory.events == self.rebuilt.events, f"{name}: random samples")

    def initialize(self, rng, first=0):
        data = rng.randbytes(6712)
        profile = rng.randbytes(900)
        for cpu in self.both:
            cpu.store(CONTROLLER, data)
            cpu.store(MAPPING, profile)
            cpu.write(CONTROLLER+272, "I", RANDOM)
            for i in range(6):
                # Both an active track and an unreported release block reuse.
                busy = i < first
                cpu.write(TRACKS+36*i, "BBBB", 0, int(busy and i % 2), 0xff, 1 if busy and not i % 2 else 255)


def compare(elf, app):
    rng = Random(0x1E07412)
    pair = TrackPair(elf, app)
    for first, delay, adjustment in product(range(7), (0, 2, 8, 255),
                                             (b"\x7f\x80", b"\xf9\x07", b"\0\0")):
        for name, address, count in (("track_start_button", 0x1E07412, 60),
                                     ("track_start_motion", 0x1E07558, 15)):
            pair.initialize(rng, first)
            for cpu in pair.both:
                cpu.adjustment = adjustment
            motion = name == "track_start_motion"
            index = pair.call(name, address, rng.randrange(count), delay, result=motion)
            require(not motion or index == first, "First available track")
            require(bool(pair.factory.events) == (first != 6), "Skip jitter on full profile")
            pair.call("track_release", 0x1E074A4, first)
    for index, step, kind in product(range(6), (0, 1, 17, 59, 60, 127, 255), (0, 1, 2, 3, 7, 255)):
        pair.initialize(rng)
        if step < 60:
            duration = rng.randrange(1, 256)
            for cpu in pair.both:
                cpu.write(STEPS+8*step, "BBBBBB", kind, 0, 255, 128, 127, duration)
        pair.call("track_load_step", 0x1E074C8, index, step)
    for first, source, kind in product(range(7), (0, 1, 239, 240, 241, 242, 243, 255), (0, 10, 11, 13, 255)):
        pair.initialize(rng, first)
        for cpu in pair.both:
            for i in range(3):
                cpu.write(MAPPING+16+i*9, "B", kind)
        pair.call("track_start_axis", 0x1E07A68, source)
        require(bool(pair.factory.events) == (240 <= source <= 242 and kind == 10 and first < 6),
                "Only follow tracks add position jitter")
    return pair.results()
