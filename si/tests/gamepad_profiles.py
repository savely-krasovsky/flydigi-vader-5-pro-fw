"""Follow Flashplay bindings from profile indexing through complete input frames."""

from struct import pack_into

from addresses import at, size
from board import controller
from machine import require
from rumble import LEVELS
from profile_pair import BUTTONS, MAPPING, MOTION, STATE, STEPS

DIRECT, TAP, DELAYED, REPLACE, CANCEL_MOTION, RELEASE, CHORD = 1, 2, 3, 4, 5, 7, 8
FOLLOW, AIM, EASE, DIRECTION, TOGGLE = 10, 11, 13, 14, 15
LEFT, RIGHT, SWITCH, PAN, LOCK = 20, 21, 22, 23, 27
REPEAT, AIM_HELD, CENTER, DRAG, PRIORITY, HOLD, CENTER_HELD = range(30, 37)
SEQUENCE, ON_RELEASE, WHILE_HELD = 40, 41, 42
NEUTRAL = (128,) * 4
DEFLECTED = (180, 45, 230, 70)


# The countdown of a feedback binding and the two levels it gives to Main.
FEEDBACK = at("feedback_ticks"), at("feedback_left"), at("feedback_right")


def set_feedback(cpu, ticks, left, right):
    for address, value in zip(FEEDBACK, (ticks, left, right)):
        cpu.write(address, "B", value)


def feedback(cpu):
    return tuple(cpu.read(address, "B")[0] for address in FEEDBACK)


def play_profiles(pair, prepare, service):
    cpu = pair.factory

    def frame(buttons=0, axes=NEUTRAL, gyro=(0, 0)):
        sample = bytearray(24)
        pack_into("<4BIxhh", sample, 1, *axes, buttons, *gyro)
        for device in pair.both:
            device.store(controller("sample"), sample)
        service()
        tracks = (cpu.read(controller(f"tracks[{i}]"), "B2xB") for i in range(6))
        return [(active, kind) for active, kind in tracks if kind != 0xff]

    def load(*, buttons=(), motion=(), axes=(), steps=(), mode=0, output=0):
        for device in pair.both:
            prepare(device)
            device.write(controller("mapping.motion_enabled"), "B", 1)  # As at dongle startup
            device.store(controller("feedback"), b"\xff"*size("FeedbackProfile"))
            device.write(MAPPING, "BB13xB", 0xfd, 0xcc, mode)
            for start, record, rows in ((at("mapping", "axes"), "AxisBinding", axes),
                                        (MOTION, "MotionBinding", motion),
                                        (BUTTONS, "ButtonBinding", buttons),
                                        (STEPS, "MotionStep", steps)):
                length = size(record)
                for index, row in enumerate(rows):
                    device.write(start+length*index, f"{length}B", *row)
        pair.call("mapping_validate", MAPPING)
        pair.call("mapping_index", budget=28000)
        for device in pair.both:
            device.write(controller("mapping.output"), "B", output)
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
                require(cpu.read(controller("chords[0].active"), "B") == (int(mask == 3),),
                        "Chord active")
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
        load(axes=(direction, direction),
             buttons=tuple((i+64, DIRECT, 80+8*i, 90) for i in range(8)))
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
        load(motion=((0, CENTER, 120, 110, 12, 12, 1, 0), (13, AIM, 60, 40, 8, 2, 2, 0)),
             output=output)
        for mask in (1, 0, 1 << 13, 0, 1, 0, 1 << 13, 0):
            frame(mask)

    load(axes=((FOLLOW, 110, 130, 10, 12, 2, 0, 0, 0), (EASE, 100, 140, 8, 14, 2, 0, 0, 0)))
    for i in range(22):
        frame(axes=(70, 60, 204, 80) if i < 12 else (115, 115, 140, 115))

    # Both motor requests expire in the same HID frame.
    for device in pair.both:
        device.write(controller("disconnect_pending"), "B", 1)
        device.write(controller("rumble.timeout"), "4B", 1, 1, 180, 90)
        device.write(LEVELS, "BB", 180, 90)
    frame()
    for start, length in ((controller("rumble.timeout"), 4), (controller("rumble.quiet"), 2),
                          (LEVELS, 2)):
        require(cpu.load(start, length) == bytes(length), "Expired rumble state")

    # A right stick override blocks the right follower immediately. The
    # switch binding blocks both and also arms a seven-frame left hold.
    for kind in (RIGHT, SWITCH):
        load(motion=((0, kind, 103, 154, 8, 9, 2, 1),), axes=(follow, follow))
        for mask in (0, 0, 1, 1, 1):
            frame(mask, DEFLECTED)
            left, right, left_wait, right_wait, block = cpu.read(
                controller("mapping.active_ticks"), "BBxBBxB")
            require((right, right_wait) == ((0, 0) if mask else (5, 3)), "Right follow inhibit")
            expected = (0, 0, 6) if mask and kind == SWITCH else (5, 3, 0)
            require((left, left_wait, block) == expected, "Left follow inhibit")

    load(motion=((0, AIM, 110, 80, 10, 14, 3, 5),), buttons=((1, CANCEL_MOTION, 90, 110),),
         axes=(follow,))
    frame(1, DEFLECTED)
    frame(1, DEFLECTED)
    require(frame(3, DEFLECTED) == [(1, FOLLOW), (1, AIM), (1, CANCEL_MOTION)], "Cancel armed")
    for delay in (30, 29):
        require(not frame(3, DEFLECTED), "Cancel did not release both contacts")
        require(cpu.read(controller("mapping.cooldown"), "B4xB") == (delay, delay),
                "Cancel cooldowns")

    # Gyro motion away from the center prevents early release. Pressing
    # again replaces the contact and delays the new one by two ticks.
    for gyro in ((290, 0), (0, 290), (-300, 0), (0, -300)):
        load(motion=((0, HOLD, 120, 120, 48, 48, 2, 0),))
        frame(1, gyro=gyro)
        frame(1, gyro=gyro)
        require(frame() == [(1, HOLD)], "Displaced hold released early")
        for expected in (0, 0, 1):
            require(frame(1) == [(expected, HOLD)], "Replacement delay")

    # A pan waits for the right stick to recenter after another stick
    # binding has claimed it. Continue to the two signed clipping limits.
    load(motion=((0, PAN, 128, 128, 255, 255, 1, 0), (1, LEFT, 80, 90, 50, 50, 0, 0)))
    for i in range(116):
        end = 255 if i < 46 else 0
        axes = NEUTRAL if i == 15 else (128, 128, end, end)
        frame(3 if 3 <= i <= 5 else 1, axes)
        point = cpu.read(controller("tracks[0].x"), "hh")
        if i == 3:
            paused = point
        if 3 < i <= 15:
            require(point == paused, "Pan resumed before neutral")
        if i == 45:
            require(point == (12284, 12284), "Upper pan limit")
    require(point == (-4096, -4096), "Lower pan limit")

    load(motion=((0, CENTER, 110, 120, 3, 5, 0, 0),), output=2)
    for i in range(10):
        frame(int(i == 0))
    require(cpu.read(controller("mapping.anchor"), "BB") == (1, 0), "Locked but untouched anchor")

    # No stick engages during the six stick steps of this sequence.
    load(buttons=((0, SEQUENCE, 0, 1),), steps=steps)
    for i in range(65):
        frame(int(i < 3))

    load()
    for device in pair.both:
        device.write(controller("le_idle"), "H", 600)
        device.write(controller("le_outstanding"), "B", 5)
    for elapsed, pending in ((600, 5),)*4 + ((601, 5), (0, 0), (1, 0)):
        frame()
        require(cpu.read(controller("le_idle"), "H") == (elapsed,),
                "Idle count with queued contacts")
        require(cpu.read(controller("le_outstanding"), "B") == (pending,),
                "Notification credit recovery")

    # A live profile can change from following to easing after the first
    # type check, but before allocation reads the current axis binding.
    def replace_follow(device):
        if device.cpu.pc != device.symbols["track_start_axis"]:
            return False
        require(device.arguments("track_start_axis", 1) == (0xf0,), "Starting the left stick")
        device.write(at("mapping", "axes[0].type"), "B", EASE)
        return True

    load(axes=(follow,))
    for device in pair.both:
        device.observe = replace_follow
    require(frame(axes=(235, 152, 128, 128)) == [(1, EASE)], "Left easing contact")
    for device in pair.both:
        require(device.observe is None, "Left binding was not reloaded")
    for x in (232, 174, 146, 128):
        frame(axes=(x, 128, 128, 128))

    # Sample a virtual stick update after neutralization. Inject the
    # coordinates at a real direction call and let the firmware choose
    # between the physical and virtual sticks with its normal filters.
    def virtual_stick(device):
        if device.cpu.pc != device.symbols["axis_direction"]:
            return False
        for member, value in (("filtered_x", -77), ("filtered_y", 0), ("activity", 77)):
            device.write(controller(f"mapping.{member}[2]"), "b", value)
        return True

    direction = (DIRECTION, 100, 120, 34, 34, 2, 0, 0, 0)
    for kind in (AIM_HELD, AIM, TOGGLE):
        for source, threshold in ((AIM, 0), (DIRECTION, 0), (DIRECTION, 1)):
            auxiliary = (source, 100, 120, 34, 34, 2, 0, 0, threshold)
            load(axes=(direction, direction, auxiliary),
                 motion=((0, kind, 110, 130, 0, 0, 80, 80),))
            for device in pair.both:
                device.observe = virtual_stick
            contacts = frame(1, (128, 128, 255, 128))
            for device in pair.both:
                require(device.observe is None, "Direction sampling callback")
            expected = AIM_HELD if kind == AIM_HELD else AIM
            require(contacts == [(1, expected)], "Virtual input contact")
            dx = 0 if source == DIRECTION and not threshold else -51
            require(cpu.read(controller("mapping.motion_dx"), "hh") == (dx, 0),
                    "Virtual input threshold")
