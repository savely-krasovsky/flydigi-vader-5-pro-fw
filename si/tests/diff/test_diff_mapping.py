"""Exercise the SI default profile, validation and limited motion slots."""

import itertools
import random

from addresses import at, field, size
from board import CONTROLLER, controller
from machine import Machine, require
from test_diff_kernel import KernelPair

MAPPING = at("mapping")
PRIORITY = controller("mapping.priority")
MODIFIER = controller("mapping.modifier")
CHORDS = controller("chords")
TRACKS = controller("tracks")
WINDOWS = ((MAPPING, size("mapping")), (CONTROLLER, 5000))
TRACK = size("MotionTrack")


class ProfileMachine(Machine):
    def fill(self, dst, value, length, unused):
        tracks = self.at(TRACKS)
        if dst == tracks:
            self.track_resets = []
        if tracks <= dst < tracks+6*TRACK:
            self.track_resets.append((dst-tracks, value, length))
        if dst == self.at(CHORDS):
            self.before_chords = self.motion_sources()
        return super().fill(dst, value, length, unused)

    def motion_sources(self):
        return self.load(PRIORITY, 6), self.load(controller("mapping.auxiliary"), 6)


def test_mapping(elf, app):
    pair = KernelPair(elf, app, WINDOWS, ProfileMachine)
    rng = random.Random(0x1E031C8)
    pair.check("Factory profile")
    profile = pair.factory.load(MAPPING, size("mapping"))
    for signature, version in itertools.product((0xfd, 0, 255), (0xbb, 0xcc, 0, 255)):
        state = rng.randbytes(5000)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.store(MAPPING, profile)
            cpu.write(MAPPING, "BB", signature, version)
        pair.call("mapping_validate", MAPPING)
        valid = signature == 0xfd and version in (0xbb, 0xcc)
        header = at("mapping", "header")
        require(valid or pair.factory.load(MAPPING, 900) == b"\xff"*900, "Erased invalid profile")
        require(not valid or pair.factory.load(header, 898) == profile[2:], "Kept valid profile")
        pair.call("mapping_index", budget=20000)

    for version, mode, trial in itertools.product((0xbb, 0xcc, 0xff), (0, 1, 3, 4, 255), range(12)):
        data = bytearray(rng.randbytes(900))
        data[:2] = bytes((0xfd, version))
        data[field("Mapping.axis_mode")] = mode
        ids = (0, 1, 10, 12, 31, 32, 43, 44, 64, 127, 128, 255)
        for i in range(15):
            row = field(f"Mapping.motion[{i}]")
            data[row:row+2] = bytes((rng.choice(ids), rng.choice((11, 15, 34, 10, 33, 255))))
        for i in range(60):
            row = field(f"Mapping.buttons[{i}]")
            data[row:row+4] = bytes((rng.choice(ids), rng.choice((4, 6, 8, 50, 255)),
                                     rng.choice(ids), rng.choice(ids)))
        if trial == 0:
            motion, buttons, steps = (field(f"Mapping.{name}")
                                      for name in ("motion", "buttons", "steps"))
            data[motion:buttons] = bytes(buttons-motion)
            for index, source, kind in ((0, 10, 11), (1, 12, 11), (2, 15, 11), (3, 2, 34),
                                        (4, 43, 11), (5, 32, 34), (6, 2, 15)):
                row = field(f"Mapping.motion[{index}]")
                data[row:row+2] = bytes((source, kind))
            data[buttons:steps] = bytes(steps-buttons)
            data[buttons:buttons+16] = bytes((32, 8, 0x81, 31, 55, 6, 0, 0,
                                                    9, 6, 0, 0, 255, 50, 66, 0))
        state = rng.randbytes(5000)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.store(MAPPING, data)
        pair.call("mapping_index", budget=20000)
        for cpu in pair.both:
            require(cpu.track_resets == [(i*TRACK, 0, TRACK) for i in range(6)],
                    "Track reset order")
            if version != 0xbb:
                require(cpu.before_chords == cpu.motion_sources(),
                        "Motion priority and auxiliary slots precede the chord reset")
        a = pair.factory
        require(a.read(at("mapping", "axis_mode"), "B") == (mode if mode < 4 else 0,), "Axis mode")
        require(not any(a.load(TRACKS, 6*TRACK)), "Six empty tracks")
        if trial == 0:
            expected = (3, 5, 0, 1, 2, 4) if version == 0xbb else (4, 5, 3, 2, 0, 1)
            require(a.read(PRIORITY, "6B") == expected, "Stable motion priority")
            require(a.read(MODIFIER, "B") == (55,), "First modifier wins")
            if version != 0xbb:
                require(a.read(CHORDS, "3B") == (0x81, 31, 0), "Chord inversion flags")
                require(a.read(controller("mapping.auxiliary"), "BB") == (255, 66),
                        "Signed auxiliary source")
    for count in range(7):
        data = bytearray(900)
        data[:2] = bytes((0xfd, 0xcc))
        for i in range(count+2):
            row = field(f"Mapping.motion[{i}]")
            data[row:row+2] = bytes((1, 34 if i < count else 15))
        for cpu in pair.both:
            cpu.store(MAPPING, data)
        pair.call("mapping_index", budget=20000)
        occupied = min(count+1, 6)
        expected = bytes(range(occupied)).ljust(6, b"\xff")
        require(pair.factory.load(PRIORITY, 6) == expected, "At most one toggle occupies a track")
    return pair.results()
