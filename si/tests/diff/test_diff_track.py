"""Exercise what a press starts in a mapped Flashplay profile."""

from itertools import product
from random import Random

from addresses import at, field
from board import controller
from machine import require
from profile_pair import BUTTONS, MAPPING, MOTION, PROFILE, TRACKS, TrackPair


def put(profile, path, values):
    start = field(f"Mapping.{path}")
    profile[start:start+len(values)] = bytes(values)


def test_actions(elf, app):
    pair = TrackPair(elf, app)
    rng = Random(0x1E07608)
    sources = (-16, 0, 6, 13, 24, 36, 43)

    def press(source):
        pair.call("mapping_press", source & 0xffffffff, budget=22000)

    for short, kind, first, lock in product((0, 1), (*range(53), 128, 255), (0, 1, 5, 6), (0, 1)):
        pair.initialize(rng, first)
        source = rng.choice(sources)
        row = rng.randrange(60 if short else 15)
        data = bytearray(b"\xff"*PROFILE)
        if short:
            step = rng.choice((0, 1, 59, 60, 255))
            put(data, f"buttons[{row}]", (source & 255, kind, step, 8))
            if step < 60:
                put(data, f"steps[{step}]", (2, 4, 240, 0x80, 0x7f, 4, 2, 255))
        else:
            put(data, f"motion[{row}]", (source & 255, kind, 5, 21, 255, 128, rng.randrange(8), 6))
        previous = rng.choice((11, 13, 23, 24, 30, 31, 33, 34, 35, 41))
        for cpu in pair.both:
            cpu.store(MAPPING, data)
            cpu.write(controller("mapping.anchor"), "B", lock)
            cpu.write(controller("mapping.motion_enabled"), "B", 1)
            if first:
                cpu.write(controller("tracks[0].source"), "BB", source & 255, previous)
                cpu.write(controller("tracks[0].binding"), "B", row)
        press(source)
    for stop in (False, True):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(MAPPING, b"\xff"*PROFILE)
            cpu.store(BUTTONS, bytes((6, 1, 10, 20, 6, 0 if stop else 2, 12, 22)))
            cpu.store(MOTION, bytes((6, 15))+bytes(6))
            cpu.write(controller("mapping.toggle"), "B", 0)
        press(6)
        require(pair.factory.read(controller("tracks[0].type"), "B") == (1,),
                "First matching binding")
        require(pair.factory.read(controller("tracks[1].type"), "B") == ((255,) if stop else (2,)),
                "Second binding")
        require(pair.factory.read(controller("mapping.toggle"), "B") == (int(not stop),),
                "Disabled entry ends both scans")
    for _ in range(200):
        pair.initialize(rng)
        data = bytearray(b"\xff"*PROFILE)
        for i in range(12):
            put(data, f"buttons[{i}]", (rng.randrange(3), rng.choice((0, 1, 3, 4, 5, 40, 51)),
                                          i, 6))
            put(data, f"motion[{i}]", (rng.randrange(3), rng.randrange(14, 37), *rng.randbytes(6)))
        for cpu in pair.both:
            cpu.store(MAPPING, data)
            cpu.write(controller("mapping.anchor"), "B", 0)
            cpu.write(controller("mapping.motion_enabled"), "B", 1)
        for source in (0, 1, 2):
            press(source)

    # Reassign the same contact as soon as the report consumes each
    # release. A held motion checks the three owners in sequence.
    pair.initialize(rng, 1)
    for cpu in pair.both:
        cpu.store(MAPPING, b"\xff"*PROFILE)
        cpu.write(MOTION, "8B", 6, 31, 5, 21, 255, 128, 7, 6)
        cpu.write(TRACKS, "4B", 1, 0, 23, 11)
        cpu.rebind = [31, 34]
    press(6)
    for cpu in pair.both:
        require(not cpu.rebind and cpu.read(TRACKS, "4B") == (0, 1, 255, 255),
                "Held motion releases each new owner")
        require(cpu.read(controller("tracks[1].type"), "B") == (31,) and
                cpu.read(controller("tracks[1].delay"), "B") == (2,),
                "New contact waits for the previous release")

    # A sequence claims the slot before sampling the binding again. Model a
    # profile replacement between that write and publication of the owner.
    for kind, next_kind, row in product((40, 41, 42), (40, 42), (0, 29, 59)):
        pair.initialize(rng)

        def reassign(cpu):
            if cpu.read(TRACKS, "B") != (0,):
                return False
            cpu.write(at("mapping", f"buttons[{row}]"), "4B", 13, next_kind, 5, 21)
            return True

        for cpu in pair.both:
            cpu.store(MAPPING, b"\xff" * PROFILE)
            cpu.write(at("mapping", f"buttons[{row}]"), "4B", 6, kind, 2, 7)
            cpu.write(at("mapping", "steps[5]"), "8B", 1, 4, 7, 0, 0, 1, 2, 33)
            cpu.write(TRACKS, "4B", 1, 0, 255, 255)
            cpu.observe = reassign
        press(6)
        require(pair.factory.read(TRACKS, "4B2H") == (0, 0, 13, next_kind, 128, 224),
                "Sequence reads the current owner after claiming the slot")
        require(pair.factory.read(controller("tracks[0].next"), "BB2xB") == (33, 21, row),
                "Replacement binding selects the first step and cancellation rule")

    # The last slot becomes a centered contact. Check that each coordinate
    # and gain becomes visible separately, before the previous timing clears.
    center = controller("tracks[5].x")

    def center_state(cpu):
        values = cpu.read(center, "4H3B")
        if not cpu.events or values != cpu.events[-1]:
            cpu.events.append(values)
        return values[-1] == 0

    for row in (0, 7, 14):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(MAPPING, b"\xff" * PROFILE)
            cpu.write(at("mapping", f"motion[{row}]"), "8B", 6, 27, 5, 21, 1, 2, 3, 4)
            cpu.write(controller("mapping.anchor"), "B", 0)
            cpu.write(controller("mapping.motion_enabled"), "B", 1)
            cpu.write(center, "4H3B", 0, 0, 0, 0, 0, 0, 1)
            cpu.observe = center_state
        press(6)
        expected = (4096, 4096, 4096, 4096, 32, 32)
        require(pair.factory.events[:7] == [expected[:n] + (0,) * (6 - n) + (1,) for n in range(7)],
                "Center publishes position before individual gains")
        require(pair.factory.events[7] == expected + (0,), "Center clears timing after both gains")
    return pair.results()
