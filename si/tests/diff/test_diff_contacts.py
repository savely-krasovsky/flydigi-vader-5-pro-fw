"""Follow repeated and suppressed contact reports for all four orientations."""

from itertools import product
from random import Random

from addresses import at, size
from board import INPUT, controller
from machine import require
from test_diff_track import TrackPair

ORIENTATION = at("mapping", "axis_mode")
CONTACTS = controller("mapping.contacts")
REPEATS = controller("mapping.repeats")
PREVIOUS = controller("previous_active")
TRACKS = controller("tracks")


def test_contacts(elf, app):
    rng = Random(0x1E08232)
    pair = TrackPair(elf, app)
    pair.windows += ((INPUT-4, 32),)

    def report(mode):
        return pair.call("flashplay_contacts", INPUT, mode, result=True)

    for orientation, mode in product((0, 1, 2, 3, 4, 255), (0, 1, 2)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.write(ORIENTATION, "B", orientation)
            cpu.store(INPUT-4, b"\x96"*32)
            cpu.store(CONTACTS, bytes(36))  # And the retry counts after them.
            for i in range(6):
                cpu.write(controller(f"tracks[{i}]"), "BBBBHH", 1, 1, i, 32 if i < 3 else 36, 200,
                          600)
        for tick in range(7):
            count = report(mode)
            require(count == (3 if tick < 6 else 0), "Three reports for each group")
            if tick < 6:
                first = 0 if tick < 3 else 3
                turned = {0: (3795, 100), 2: (300, 3995), 3: (3995, 3795)}
                x, y = turned.get(orientation, (100, 300))
                require(pair.factory.read(INPUT, "BHH") == (4*first+3, x, y),
                        "Contact identity and rotation")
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
                cpu.write(ORIENTATION, "B", case%5)
                cpu.write(controller(f"tracks[{i}]"), "BBBB", active, 1, i, kind)
                cpu.write(controller(f"mapping.repeats[{i}]"), "B", i % 2)
        for mode in (0, 1, 1, 1, 2, 0):
            report(mode)
    # Consume each retry as a new cache byte arrives, simulating a sender
    # between writes. Every change must renew the retry count. A release
    # only replaces the ID. Rotation belongs to the entire scan.
    for mode, active, kind, flip in product((0, 1), (0, 1), (30, 32, 36), (False, True)):
        pair.initialize(rng)
        histories = {cpu: [] for cpu in pair.both}

        def observe(cpu):
            history = histories[cpu]
            current = cpu.load(CONTACTS, 5)
            remaining, = cpu.read(REPEATS, "B")
            if not history or current != history[-1][0]:
                history.append((current, remaining))
                if remaining:
                    cpu.write(REPEATS, "B", 0)
            if flip and cpu.read(controller("tracks[0].released"), "B") == (0,):
                cpu.write(ORIENTATION, "B", 3)
            if flip and cpu.read(PREVIOUS, "B") == (active,):
                cpu.write(TRACKS, "B", 1 - active)
            return False

        for cpu in pair.both:
            cpu.write(ORIENTATION, "B", 1)
            cpu.store(INPUT, bytes(17))
            cpu.store(TRACKS, bytes(size("Controller.tracks")))
            cpu.store(CONTACTS, bytes(36))  # And the retry counts after them.
            cpu.store(CONTACTS, b"\xf9" * 5)
            cpu.store(PREVIOUS, b"\xff" * 6)
            for index in range(1, 6):
                cpu.write(controller(f"mapping.contacts[{index}]"), "B", index * 4)
            cpu.write(TRACKS, "BBBBHH", active, 1, 0, kind, 2000, 3000)
            cpu.observe = observe
        report(mode)
        for cpu in pair.both:
            cpu.observe = None
        expected = histories[pair.factory]
        accepted = not mode or kind != 30
        down = active and accepted
        require(pair.factory.read(TRACKS, "B") == (1 - active if accepted and flip else active,),
                "Track activity sampled before publication")

        require(len(expected) == (6 if down else 2) and
                all(remaining == 3 for _, remaining in expected[1:]),
                "Contact byte retry count")
        if down:
            require(expected[-1][0] == b"\x03\xe8\x03\xdc\x05",
                    "Orientation sampled before the scan")
        require(histories[pair.rebuilt] == expected, "Contact publication order")

    return pair.results()
