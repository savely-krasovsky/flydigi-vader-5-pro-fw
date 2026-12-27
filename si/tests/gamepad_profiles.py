"""Follow Flashplay bindings from profile indexing through complete input frames."""

from struct import pack_into

from board import CONTROLLER
from diff_track import BUTTONS, MAPPING, MOTION, STATE, STEPS, TRACKS
from machine import require
from rumble import LEVELS, RUMBLE

DIRECT, TAP, DELAYED, REPLACE, CANCEL_MOTION, RELEASE, CHORD = 1, 2, 3, 4, 5, 7, 8
FOLLOW, AIM, EASE, DIRECTION, TOGGLE = 10, 11, 13, 14, 15
LEFT, RIGHT, SWITCH, PAN, LOCK = 20, 21, 22, 23, 27
REPEAT, AIM_HELD, CENTER, DRAG, PRIORITY, HOLD, CENTER_HELD = range(30, 37)
SEQUENCE, ON_RELEASE, WHILE_HELD = 40, 41, 42
NEUTRAL = (128,) * 4
DEFLECTED = (180, 45, 230, 70)


def play_profiles(pair, prepare, service):
    cpu = pair.factory

    def frame(buttons=0, axes=NEUTRAL, gyro=(0, 0)):
        sample = bytearray(24)
        pack_into("<4BIxhh", sample, 1, *axes, buttons, *gyro)
        for device in pair.both:
            device.store(CONTROLLER+944, sample)
        service()
        tracks = (cpu.read(TRACKS+i*36, "B2xB") for i in range(6))
        return [(active, kind) for active, kind in tracks if kind != 0xff]

    def load(*, buttons=(), motion=(), axes=(), steps=(), mode=0, output=0):
        for device in pair.both:
            prepare(device)
            device.write(STATE+134, "B", 1)  # Motion enabled at dongle startup
            device.store(CONTROLLER+724, b"\xff"*16)
            device.write(MAPPING, "BB13xB", 0xfd, 0xcc, mode)
            for start, size, rows in ((MAPPING+16, 9, axes), (MOTION, 8, motion),
                                      (BUTTONS, 4, buttons), (STEPS, 8, steps)):
                for index, row in enumerate(rows):
                    device.write(start+size*index, f"{size}B", *row)
        pair.call("mapping_validate", 0x1E031B2, MAPPING)
        pair.call("mapping_index", 0x1E031C8, budget=28000)
        for device in pair.both:
            device.write(STATE+38, "B", output)
        # Drain releases from the empty contacts before pressing a button.
        frame()
        frame()

    for kind, durations in ((DIRECT, (7, 0)), (TAP, (6, 0)), (DELAYED, (7, 0)),
                            (CANCEL_MOTION, (1, 0)), (RELEASE, (0, 4))):
        load(buttons=((0, kind, 80, 120),))
        pressed = [frame(1) for _ in range(7)]
        released = [frame() for _ in range(6)]
        ticks = tuple(sum((1, kind) in contacts for contacts in samples)
                      for samples in (pressed, released))
        require(ticks == durations, f"Unexpected contact lifetime for action {kind}: {ticks}")

    # Bit seven of each source lets that individual key pass through.
    # Releasing either key preserves the survivor without a new press.
    for keep in range(4):
        first, second = (keep & 1) << 7, 1 | ((keep & 2) << 6)
        load(buttons=((32, CHORD, first, second), (32, DIRECT, 80, 80),
                      (0, DIRECT, 40, 40), (1, DIRECT, 90, 90)))
        for key in (1, 2):
            for mask, expected in ((key, key if keep else 0), (3, keep), (key, key), (0, 0)):
                frame(mask)
                require(cpu.read(STATE, "I") == (expected,), "Chord pass-through")
                require(cpu.read(CONTROLLER+1250, "B") == (int(mask == 3),), "Chord active")
        for mask in (3, 3, 3, 3, 2, 0, 1, 1, 1, 1, 3, 0, 2, 2, 2, 2, 3, 1, 0):
            frame(mask)

    for kind in (AIM, TOGGLE, LEFT, RIGHT, SWITCH, PAN, LOCK, REPEAT, AIM_HELD,
                 CENTER, DRAG, PRIORITY, HOLD, CENTER_HELD):
        load(motion=((0, kind, 100, 130, 45, 35, 6, 7),))
        for i in range(13):
            frame(int(i < 7), DEFLECTED if i in (1, 2, 5, 6) else NEUTRAL, (123, -462))

    for side in (LEFT, RIGHT, SWITCH):
        load(motion=((0, side, 120, 120, 10, 5, 0, 0),), buttons=((1, REPLACE, 40, 60),))
        for mask in (1, 3, 3, 3, 3, 3, 3, 3, 2, 0):
            contacts = frame(mask, (128, 40, 180, 128))
            expected = [(1, REPLACE if mask & 2 else side)] if mask else []
            require(contacts == expected, "Replacement must reuse the stick contact")

    # The frame activating the track resets its counter. Twelve subsequent
    # pressed samples are needed to keep a centered contact past release.
    for count in (1, 2, 6, 11, 12, 13, 14):
        load(motion=((0, HOLD, 100, 100, 40, 10, 3, 2),))
        for _ in range(count):
            frame(1)
        require(bool(frame()) == (count > 12), "Hold threshold on release")
        frame()
        frame()

    for first, second in ((DIRECT, REPLACE), (DELAYED, REPLACE), (TAP, REPLACE),
                          (TAP, DELAYED), (DIRECT, DELAYED), (RELEASE, REPLACE), (TAP, TAP)):
        load(buttons=((0, first, 40, 40), (1, second, 80, 80)))
        for mask in (1, 3, 3, 3, 3, 3, 3, 3, 2, 0):
            frame(mask)

    follow = (FOLLOW, 110, 120, 100, 110, 0, 0, 0, 0)
    ease = (EASE, 80, 90, 60, 70, 0, 0, 0, 0)
    # Exercise all eight step types in order, including exclusive left
    # stick steps while an ordinary follow binding is also present.
    steps = tuple((i, 120, 140, 12, 8, 6, 1, i if i < 8 else 0xff) for i in range(1, 9))
    for kind in (SEQUENCE, ON_RELEASE, WHILE_HELD):
        load(buttons=((0, kind, 0, 1),), steps=steps, axes=(follow,))
        for i in range(75):
            frame(int(i < 5 or kind == WHILE_HELD), DEFLECTED)

    for kind in (FOLLOW, EASE, DIRECTION):
        load(axes=((kind, 100, 130, 45, 35, 2, 2, 3, 60),)*2)
        for i in range(15):
            frame(axes=DEFLECTED if i in (1, 2, 5, 6) else NEUTRAL)

    for mode in range(4):
        load(axes=(follow, ease), mode=mode,
             motion=((0, RIGHT, 126, 130, 6, 3, 2, 0), (1, SWITCH, 120, 155, 4, 3, 2, 100),
                     (2, REPEAT, 90, 110, 1, 2, 3, 0)),
             buttons=((3, CANCEL_MOTION, 140, 150), (4, DELAYED, 70, 80)))
        for mask in (0, 1, 1, 1, 0, 2, 3, 3, 0, 4, 5, 7, 6, 4, 0, 4, 4, 12, 16, 17, 16, 16, 0):
            frame(mask, (210, 235, 51, 14), (10, -20))
            frame(mask)

    for threshold in (0, 1):
        direction = (DIRECTION, 100, 120, 34, 34, 2, 0, 0, threshold)
        load(axes=(direction, direction), buttons=tuple((i+64, DIRECT, 80+8*i, 90) for i in range(8)))
        for x, y in ((0, 128), (128, 255), (255, 128), (128, 0), (200, 200),
                     (200, 30), (30, 200), (30, 30), (128, 128)):
            for _ in range(2):
                frame(axes=(x, y, x, y))
        for kind in (AIM, TOGGLE, AIM_HELD):
            load(axes=(direction, direction), motion=((0, kind, 120, 100, 35, 35, 9, 9),
                                                     (1, AIM_HELD, 100, 80, 10, 20, 12, 14)))
            for mask in (1, 1, 3, 2, 0, 1, 0):
                for axis in (NEUTRAL, (184, 31, 77, 33)):
                    frame(mask, axis, (45, -32))

    for kind in (AIM, AIM_HELD):
        load(motion=((0, kind, 120, 120, 20, 10, 1, 1), (1, AIM_HELD, 130, 130, 10, 15, 3, 2)))
        for mask in (1, 1, 3, 3, 3, 3, 2, 0):
            frame(mask)
    for output in range(4):
        load(motion=((0, CENTER, 120, 110, 12, 12, 1, 0), (13, AIM, 60, 40, 8, 2, 2, 0)), output=output)
        for mask in (1, 0, 1 << 13, 0, 1, 0, 1 << 13, 0):
            frame(mask)

    load(axes=((FOLLOW, 110, 130, 10, 12, 2, 0, 0, 0), (EASE, 100, 140, 8, 14, 2, 0, 0, 0)))
    for i in range(22):
        frame(axes=(70, 60, 204, 80) if i < 12 else (115, 115, 140, 115))

    # Both motor requests expire in the same HID frame.
    for device in pair.both:
        device.write(CONTROLLER+440, "B", 1)
        device.write(RUMBLE+2, "4B", 1, 1, 180, 90)
        device.write(LEVELS, "BB", 180, 90)
    frame()
    for start, size in ((RUMBLE+2, 4), (RUMBLE+11, 2), (LEVELS, 2)):
        require(cpu.load(start, size) == bytes(size), "Expired rumble state")
