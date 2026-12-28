"""Run individual stages of the original gamepad loop between instruction boundaries."""

from itertools import product
from random import Random

from addresses import at, field, size
from board import CONTROLLER, controller
from gamepad_profiles import FEEDBACK, feedback, set_feedback
from machine import MEMCPY, RETURN, STACK, require
from test_diff_flashplay import DELAY
from test_diff_track import MAPPING, RANDOM, STATE, TRACKS, Profile, TrackPair

# Where the factory code has each stage within gamepad_service. The number of
# a stage is also the seed of its test.
SERVICE = at("gamepad_service")
FRAME, FRAME_END, CONTROLS, MOTION, TICK, OUTPUT = (
    SERVICE + offset for offset in (1636, 2212, 2496, 4164, 5814, 8064))
INPUT = controller("flashplay_input")
CHORDS = controller("chords")
AXES = at("mapping", "axes")
CLEAR_STATE = bytes(size("MappingState"))
CLEAR_TRACK = bytes(size("MotionTrack"))
EMPTY_PROFILE = b"\xff"*size("mapping")
NO_CHORDS = b"\xff"*size("Controller.chords")
NO_FEEDBACK = b"\x01"+b"\xff"*15
NO_PRIORITY = b"\xff"*6


class FramePair(TrackPair):
    def __init__(self, elf, app, start, end, name, model=Profile):
        super().__init__(elf, app, model)
        self.start, self.name = start, name
        for cpu in self.both:
            cpu.cpu.set_reg("icfg", 0x300)  # Tasks run with interrupts enabled.
        self.factory.hook(end, lambda *_: self.factory.cpu.set_reg("rets", RETURN))

    def tick(self, *args):
        # The application keeps its controller pointer in r9 for the whole loop.
        self.factory.cpu.set_reg(9, CONTROLLER)
        self.call(self.name, *args, stage=self.start, budget=75000)


def test_controls(elf, app):
    rng = Random(CONTROLS)
    pair = FramePair(elf, app, CONTROLS, MOTION, "mapping_controls", Profile)
    for left, right, blocking in product((10, 13, 14, 255), (10, 13, 14, 255),
                                          (10, 20, 21, 22, 23, 40, 41, 42, 255)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(MAPPING, EMPTY_PROFILE)
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(CHORDS, NO_CHORDS)
            cpu.write(AXES, "B", left)
            cpu.write(at("mapping", "axes[1].type"), "B", right)
            cpu.write(TRACKS, "BBBB", 1, 0, 240, blocking)
            cpu.write(controller("tracks[0].duration"), "BB", 2, 7)
            for i in range(8):
                cpu.write(at("mapping", f"buttons[{i}]"), "BBBB", 64+i, 1, 10*i, 30*i)
        for x, y in ((0, 128), (128, 0), (255, 128), (128, 255), (128, 128), (60, 65)):
            for cpu in pair.both:
                cpu.write(INPUT, "IBBBB", 0, x, y, y, x)
            pair.tick()

    for keep, active in product((0, 1, 2, 3), (0, 1, 2)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(MAPPING, EMPTY_PROFILE)
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(controller("hold_ticks"), bytes(32))
            cpu.store(CHORDS, NO_CHORDS)
            cpu.write(CHORDS, "BBB", 6 | ((keep & 1) << 7), 14 | ((keep & 2) << 6), active)
            for i, key in enumerate((6, 14, 32, 13)):
                cpu.write(at("mapping", f"buttons[{i}]"), "BBBB", key, 1, i, i)
        for buttons in (0, 64, 64, 64, 64, 0x4040, 0x4040, 0x4000, 0, 0x4040, 64, 0, 0x2000):
            for cpu in pair.both:
                cpu.write(INPUT, "I", buttons)
            pair.tick()
    for _ in range(200):
        pair.initialize(rng)
        axes = rng.choice((10, 14)), rng.choice((10, 13, 14))
        for cpu in pair.both:
            cpu.store(MAPPING, EMPTY_PROFILE)
            cpu.write(AXES, "B8xB", *axes)
        pair.tick()
        require(pair.factory.read(controller("mapping.use_bank"), "B") == (0,),
                "New frame uses live buttons")
    # The button mask is sampled before the contact phase changes.
    # Both sticks are then captured before either one is normalized.
    for phase, buttons in product((0, 1, 255), (0, 0x4100, 0x80000001)):
        pair.initialize(rng)

        def replace_sample(cpu):
            if cpu.read(controller("touch_alternate"), "B") == (phase,):
                return False
            cpu.write(INPUT, "I4B", buttons ^ 0xffffffff, 220, 150, 80, 112)
            cpu.observe = replace_right
            return False

        def replace_right(cpu):
            if cpu.read(controller("mapping.magnitude"), "B") == (0,):
                return False
            cpu.write(controller("flashplay_input.axes[2]"), "BB", 128, 128)
            return True

        for cpu in pair.both:
            cpu.store(MAPPING, EMPTY_PROFILE)
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(CHORDS, NO_CHORDS)
            cpu.write(controller("touch_alternate"), "B", phase)
            cpu.write(INPUT, "I4B", buttons, 128, 128, 128, 128)
            cpu.observe = replace_sample
        pair.tick()
        for cpu in pair.both:
            require(cpu.observe is None and
                    cpu.read(controller("touch_alternate"), "B") == ((phase+1) & 255,),
                    "Observed the phase change and first normalization")
            require(cpu.read(STATE, "I") == (buttons,), "Buttons before the phase change")
            require(cpu.read(controller("mapping.magnitude[1]"), "B")[0] > 0,
                    "Right stick before left normalization")
    # Blocking the left stick arms a seven-frame hold and consumes
    # the first frame immediately. The right stick has no such hold.
    for side, kind, step in ((0, 20, 0), (0, 22, 0), (0, 40, 7), (0, 42, 8),
                             (1, 21, 0), (1, 22, 0)):
        pair.initialize(rng)
        traces = []
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(MAPPING, EMPTY_PROFILE)
            cpu.write(at("mapping", f"axes[{side}].type"), "B", 10)
            cpu.store(CHORDS, NO_CHORDS)
            cpu.write(INPUT, "I4B", 0, 128, 128, 128, 128)
            cpu.write(TRACKS, "BBBB", 1, 0, 0, kind)
            cpu.write(controller("tracks[0].duration"), "BB", 2, step)
            cpu.write(controller(f"mapping.active_ticks[{side}]"), "B", 5)
            cpu.write(controller(f"mapping.cooldown[{side}]"), "B", 3)
            trace = []
            traces.append(trace)

            def observe(cpu, trace=trace):
                values = tuple(cpu.read(controller(f"mapping.{member}"), "B")[0] for member in
                               ("left_block", f"active_ticks[{side}]", f"cooldown[{side}]"))
                if not trace or trace[-1] != values:
                    trace.append(values)
                return values[1:] == (0, 0)

            cpu.observe = observe
        pair.tick()
        expected = [(0, 5, 3)]
        if not side:
            expected.extend(((7, 5, 3), (6, 5, 3)))
        delay = 0 if side else 6
        expected.extend(((delay, 0, 3), (delay, 0, 0)))
        require(traces[0] == traces[1] == expected, f"Follow block {side}: {traces}")
        for cpu in pair.both:
            cpu.write(controller("tracks[0].type"), "B", 255)
        for _ in range(7):
            pair.tick()
            delay = max(delay-1, 0)
            require(pair.factory.read(controller("mapping.left_block"), "B") == (delay,),
                    "Remaining follow hold")
    # A direct mapping starts a contact and calls out for its jitter.
    # Replace both flags and hold counts inside that callback.
    for keep, changed in product(range(4), repeat=2):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(MAPPING, EMPTY_PROFILE)
            cpu.store(CHORDS, NO_CHORDS)
            cpu.store(controller("hold_ticks"), bytes(32))
            cpu.write(INPUT, "I4B", 0x4040, 128, 128, 128, 128)
            cpu.write(CHORDS, "BBB", 6 | ((keep & 1) << 7), 14 | ((keep & 2) << 6), 0)
            cpu.write(at("mapping", "buttons"), "BBBB", 32, 1, 9, 10)

            def change_chord(*args, cpu=cpu):
                cpu.write(controller("hold_ticks[6]"), "B", 4 if changed & 1 else 1)
                cpu.write(controller("hold_ticks[14]"), "B", 4 if changed & 2 else 1)
                cpu.write(CHORDS, "BB", 6 | ((changed & 1) << 7), 14 | ((changed & 2) << 6))
                return cpu.adjust(*args)

            cpu.hook(RANDOM, change_chord)
        pair.tick()
        retained = keep or changed
        expected = (retained & 1) << 6 | (retained & 2) << 13
        for cpu in pair.both:
            require(len(cpu.events) == 1 and cpu.read(STATE, "I") == (expected,),
                    "Latched chord flags and live hold counters")
    return pair.results()


def test_easing(elf, app):
    pair = FramePair(elf, app, CONTROLS, MOTION, "mapping_controls", Profile)
    rng = Random(CONTROLS)
    # At the start of the right contact, replace the original positive
    # input while the contact routine runs. The timer uses the new sample.
    for level, ticks in product((-1, 0, 1), (0, 1, 4, 255)):
        def change_activity(cpu):
            if cpu.cpu.pc != cpu.symbols["track_start_axis"]:
                return False
            cpu.write(controller("mapping.activity[1]"), "b", level)
            return True

        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(MAPPING, EMPTY_PROFILE)
            cpu.store(CHORDS, NO_CHORDS)
            cpu.store(controller("hold_ticks"), bytes(32))
            cpu.write(controller("mapping.active_ticks[1]"), "B", ticks)
            cpu.write(INPUT, "I4B", 0, 128, 128, 255, 128)
            cpu.write(at("mapping", "axes[1].type"), "B", 13)
            cpu.observe = change_activity
        pair.tick()
        expected = 1 if level > 0 else max(0, ticks-1)
        for cpu in pair.both:
            require(cpu.observe is None, "Right contact started")
            require(cpu.read(controller("mapping.active_ticks[1]"), "B") == (expected,),
                    "Activity after right contact start")
    return pair.results()


def test_directions(elf, app):
    pair = FramePair(elf, app, CONTROLS, MOTION, "mapping_controls", Profile)
    rng = Random(CONTROLS)
    # The real direction classifier always returns 0..3. Inject its return
    # value to distinguish the two default cases from a wrapped shift.
    for direction, masks, presses in (
            (0, (1, 16), [64]), (1, (2, 32), [69, 65]),
            (2, (4, 64), [70]), (3, (8, 128), [71, 67]),
            (4, (0, 0), []), (255, (0, 0), []),
            (256, (1, 16), [64]), (259, (8, 128), [71, 67])):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(MAPPING, EMPTY_PROFILE)
            cpu.store(CHORDS, NO_CHORDS)
            cpu.store(controller("hold_ticks"), bytes(32))
            cpu.write(controller("axis_directions"), "BB", 4, 16)
            cpu.write(INPUT, "I4B", 0, 255, 128, 128, 0)
            cpu.write(AXES, "B8xB", 14, 14)
            cpu.hook("axis_direction", lambda *_: direction)
            cpu.hook("mapping_press",
                     lambda key, *_, m=cpu: m.events.append(key))
        pair.tick()
        require(pair.factory.read(controller("axis_directions"), "BB") == masks,
                "Both direction masks updated")
        require(pair.factory.events == presses, "Press only newly selected directions")
    return pair.results()


def test_motion(elf, app):
    pair = FramePair(elf, app, MOTION, TICK, "mapping_motion", Profile)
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
                cpu.write(AXES, "B8xB7xBB", left, right, threshold, left)
                cpu.write(at("mapping", f"motion[{binding}]"), "BB", source, kind)
                cpu.write(STATE, "I", pressed << source)
                cpu.write(controller("mapping.activity"), "3b", *levels)
                cpu.write(controller("mapping.motion_cooldown"), "BB", delay, held)
                cpu.write(controller("mapping.priority"), "7B",
                          255, row, 255, 255, 255, 255, toggle)
                cpu.write(controller("mapping.anchor"), "B", lock)
                cpu.write(controller("mapping.use_bank"), "B", 0)
                cpu.write(controller("tracks[0].source"), "BB", source, existing)
            pair.tick()
    # Exercise both gyro users, the stick fallback and the idle timer.
    for kind, change in product(("held", "bound", "stick", "idle"),
                                ("none", "input", "published", "cooldown", "timer")):
        def replace(cpu):
            if change == "input" and cpu.read(controller("mapping.gyro_x"), "h") == (120,):
                cpu.write(controller("flashplay_input.gyro_y"), "h", 150)
            elif change == "published" and cpu.read(controller("mapping.gyro_y"), "h") == (-80,):
                cpu.write(controller("mapping.gyro_x"), "hh", 250, 94)
            elif change == "cooldown" and cpu.read(controller("mapping.motion_dy"), "h") != (-301,):
                cpu.write(controller("mapping.motion_cooldown"), "B", 1)
            elif change == "timer" and cpu.read(controller("mapping.motion_dy"), "h") != (-301,):
                cpu.write(controller("mapping.motion_ticks"), "B", 7)
            else:
                return False
            return True

        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(MAPPING, bytes(size("mapping")))
            cpu.write(controller("flashplay_input.gyro_x"), "hh", 120, -80)
            cpu.write(STATE, "I", 1)
            cpu.write(controller("mapping.motion_ticks"), "B", 4)
            cpu.write(controller("mapping.motion_dx"), "hh", 302, -301)
            cpu.store(controller("mapping.priority"), NO_PRIORITY)
            if kind == "held":
                cpu.write(controller("tracks[0].source"), "BB", 0, 31)
                cpu.write(controller("tracks[0].scale_x"), "4B", 48, 48, 0, 0)
            elif kind == "bound":
                cpu.write(at("mapping", "motion"), "8B", 0, 15, 9, 10, 48, 48, 0, 0)
                cpu.write(controller("mapping.priority"), "B", 0)
                cpu.write(controller("mapping.toggle"), "B", 1)
            elif kind == "stick":
                cpu.write(AXES, "5B", 11, 9, 10, 80, 80)
                cpu.write(controller("mapping.filtered_x"), "b", 58)
                cpu.write(controller("mapping.activity"), "b", 58)
            if change != "none":
                cpu.observe = replace
        pair.tick()
        for cpu in pair.both:
            require(cpu.observe is None, "Observed motion publication")
            if kind in ("held", "bound"):
                require(cpu.read(controller("mapping.motion_dx"), "hh") == (120, -80),
                        "Gyro sample used for movement")
            if kind in ("bound", "stick"):
                expected = 255 if change == "cooldown" else 11
                require(cpu.read(controller("tracks[0].type"), "B") == (expected,),
                        "Cooldown before allocation")
                require(cpu.read(controller("mapping.motion_ticks"), "B") == (10,),
                        "New contact timer")
            if kind == "idle":
                expected = 6 if change == "timer" else 3
                require(cpu.read(controller("mapping.motion_ticks"), "B") == (expected,),
                        "Idle timer after movement")
    # The curve works on a local copy. The gain pair still belongs to
    # the live binding and can change before the curve returns.
    for kind, selection, sign in product(("held", "bound", "priority", "stick"), (0, 1), (-1, 1)):
        axis = selection if kind == "stick" else selection+1
        gain = {"held": controller("tracks[0].curve_x"),
                "bound": at("mapping", "motion[0].curve_x"),
                "priority": at("mapping", f"axes[{axis}].scale_x"),
                "stick": at("mapping", f"axes[{axis}].scale_x")}[kind]

        def change_gain(cpu):
            if cpu.cpu.pc != cpu.symbols["axis_curve"]:
                return False
            cpu.write(gain, "bb", 80*sign, -80*sign)
            cpu.write(controller(f"mapping.filtered_x[{axis}]"), "b", -25)
            cpu.write(controller(f"mapping.filtered_y[{axis}]"), "b", 16)
            return True

        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(MAPPING, bytes(size("mapping")))
            cpu.store(controller("mapping.priority"), NO_PRIORITY)
            cpu.write(STATE, "I", 1)
            cpu.write(controller(f"mapping.filtered_x[{axis}]"), "b", 80)
            cpu.write(controller(f"mapping.filtered_y[{axis}]"), "b", -40)
            cpu.write(controller(f"mapping.activity[{axis}]"), "b", 80)
            if kind == "held":
                cpu.write(controller("tracks[0].source"), "BB", 0, 31)
                cpu.store(controller("tracks[0].scale_x"), bytes(4))
            if kind in ("bound", "priority"):
                cpu.write(controller("mapping.priority"), "B", 0)
                cpu.write(at("mapping", "motion"), "BB", 0, 34 if kind == "priority" else 11)
            if kind in ("stick", "priority"):
                cpu.write(at("mapping", f"axes[{axis}].type"), "B", 11)
            cpu.observe = change_gain
        pair.tick()
        for cpu in pair.both:
            require(cpu.observe is None, "Selected motion input")
            require(cpu.read(controller("mapping.motion_dx"), "hh") == (54*sign, 27*sign),
                    "Live gains after curve")

    # The virtual axis can contribute when the right stick is at rest.
    # A directional binding must explicitly enable the threshold.
    for kind, threshold, busy in product(("held", "bound", "toggle"), (0, 1), (0, 6)):
        pair.initialize(rng, busy)
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(MAPPING, bytes(size("mapping")))
            cpu.store(controller("mapping.priority"), NO_PRIORITY)
            cpu.write(controller("flashplay_input.gyro_x"), "hh", 0, 0)
            cpu.write(STATE, "I", 1)
            cpu.write(controller("mapping.filtered_x[2]"), "b", 80)
            cpu.write(controller("mapping.filtered_y[2]"), "b", -40)
            cpu.write(controller("mapping.activity[2]"), "b", 80)
            cpu.write(at("mapping", "axes[2].type"), "B7xB", 14, threshold)
            if kind == "held":
                cpu.write(controller("tracks[0].source"), "BB", 0, 31)
                cpu.write(controller("tracks[0].scale_x"), "4b", 0, 0, 80, 80)
            else:
                cpu.write(controller("mapping.priority"), "B", 0)
                cpu.write(controller("mapping.toggle"), "B", kind == "toggle")
                cpu.write(at("mapping", "motion"), "8B",
                          0, 15 if kind == "toggle" else 11, 9, 10, 0, 0, 80, 80)
        before = pair.factory.load(TRACKS, size("Controller.tracks"))
        pair.tick()
        expected = (54, -27) if threshold else (0, 0)
        require(pair.factory.read(controller("mapping.motion_dx"), "hh") == expected,
                "Directional axis fallback")
        if busy:
            require(pair.factory.load(TRACKS, size("Controller.tracks")) == before,
                    "Preserve six occupied tracks")
        if kind != "held":
            require(pair.factory.read(controller("mapping.motion_ticks"), "B") == (10,),
                    "Motion timer even at capacity")
    # Normal lookups return 0 or 1. Supply other register values too to
    # distinguish equality from a nonzero or masked test. When a held
    # source is active the timer is sampled again after its movement.
    for held, result in product((False, True), (0, 1, 2, 255, 256, 257)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(MAPPING, bytes(size("mapping")))
            cpu.write(controller("flashplay_input.gyro_x"), "hh", 48, -48)
            cpu.store(controller("mapping.priority"), NO_PRIORITY)
            if held:
                cpu.write(controller("tracks[0].source"), "BB", 6, 31)
                cpu.write(controller("tracks[0].scale_x"), "bb", 5, 9)
            else:
                cpu.write(controller("mapping.priority"), "B", 0)
                cpu.write(at("mapping", "motion"), "8B", 6, 11, 2, 3, 5, 9, 0, 0)

            def sample(source, *_, cpu=cpu):
                require(source == 6, "Check selected motion source")
                if held:
                    require(cpu.read(controller("mapping.held_cooldown"), "B") == (2,),
                            "Held timer started")
                    cpu.write(controller("mapping.held_cooldown"), "B", 4)
                else:
                    # A priority binding adds its offsets even on a centered stick.
                    cpu.write(at("mapping", "motion[0].type"), "B", 34)
                    cpu.write(at("mapping", "motion[0].curve_x"), "bb", 10, -3)
                return result

            cpu.hook("mapping_active", sample)
        pair.tick()
        active = result == 1
        movement = (5, -9) if held else (15, -12)
        for cpu in pair.both:
            require(cpu.read(controller("mapping.motion_dx"), "hh") ==
                    (movement if active else (0, 0)),
                    "Only an active source contributes motion")
            if held:
                require(cpu.read(controller("mapping.held_cooldown"), "B") == (3 if active else 1,),
                        "Held timer handoff")
    return pair.results()


def test_tick(elf, app):
    pair = FramePair(elf, app, TICK, OUTPUT, "mapping_tick", Profile)
    rng = Random(TICK)
    for kind, time, held, delay in product(
            (*range(43), 255), (0, 1, 2, 3, 4, 5, 6, 7, 15, 254, 255), (0, 1), (0, 2)):
        index = rng.randrange(6)
        track = controller(f"tracks[{index}]")
        pair.initialize(rng)
        source = rng.choice((240, 241)) if kind in (10, 13) else 0
        level = rng.choice((0, 64, 127))
        x, y = rng.randrange(8200), rng.randrange(8200)
        duration = rng.choice((1, 2, 5, 10))
        for cpu in pair.both:
            cpu.write(STATE, "I", held)
            cpu.write(controller("mapping.activity[1]"), "b", level)
            cpu.write(controller("mapping.active_ticks"), "BB", 1, 1)
            cpu.write(controller("mapping.motion_ticks"), "B", 1)
            cpu.write(controller("mapping.motion_dx"), "hh", 123, -123)
            cpu.write(controller("mapping.suppression"), "B", 0)
            cpu.write(controller("mapping.anchor"), "B", held)
            cpu.write(controller("mapping.use_bank"), "B", 0)
            cpu.write(track, "BBBB4H4BhhHBBB", time != 0, 0, source, kind, x, y, x+8, y+10,
                      8, 6, duration, 3, 20, -51, time, delay, 0, 0)
            cpu.write(controller(f"tracks[{index}].next"), "BBBB", 255, 255, 3, delay)
        pair.tick()
        if time < 2:
            pair.tick()
    for kind, step, cancel in product((40, 41, 42), (*range(11), 255), (0, 1)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.write(controller("mapping.use_bank"), "B", 0)
            cpu.write(TRACKS, "BBBB", 0, 0, 0, kind)
            cpu.write(controller("tracks[0].ticks"), "H", 0)
            cpu.write(controller("tracks[0].next"), "BBBB", 0, 1, 0, 1)
            cpu.write(at("mapping", "steps"), "BBBBBBBB", step, 12, 210, 64, 128, 4, 1, 255)
        for tick in range(12):
            for cpu in pair.both:
                pressed = tick == 0 or kind == 42
                cpu.write(STATE, "I", int(pressed) | (cancel << 1 if tick == 6 else 0))
            pair.tick()
    for _ in range(220):
        pair.initialize(rng)
        for i in range(6):
            kind = rng.choice((1, 3, 5, 7, 10, 11, 13, 20, 21, 22, 23, 30, 31, 33, 35, 36))
            for cpu in pair.both:
                cpu.write(controller(f"tracks[{i}]"), "BBBB", 1, 0, i, kind)
                cpu.write(STATE, "I", 63)
                cpu.write(controller("mapping.use_bank"), "B", 0)
        pair.tick()
    for dx, dy, frames in product((-200, -199, 0, 199, 200), (-200, -199, 0, 199, 200), (11, 12)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.write(STATE, "I", 0)
            cpu.write(TRACKS, "BBBB4H", 1, 0, 3, 35, 4096+dx, 4096+dy, 4096, 4096)
            cpu.write(controller("tracks[0].duration"), "BxhhH", 4, frames, 0, 0)
        pair.tick()
        released = frames == 11 and abs(dx) < 200 and abs(dy) < 200
        require(pair.factory.read(controller("tracks[0].released"), "B") == (int(released),),
                "Short hold release boundary")
    # A button can be held, a chord cannot: its number is no bit of the buttons.
    for source, buttons in product((31, 32, 43, 255), (0, 0xffffffff)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.write(STATE, "I", buttons)
            cpu.write(TRACKS, "BBBB4H", 1, 0, source, 35, 4096, 4096, 0, 0)
            cpu.write(controller("tracks[0].duration"), "BxhhH", 4, 0, 0, 0)
        pair.tick()
        require(pair.factory.read(controller("tracks[0].released"), "B") == (int(source > 31),),
                "Only a button holds a contact")
    for level in (0, 1, 127):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.write(STATE, "I", 1)
            cpu.write(controller("mapping.activity[1]"), "B", level)
            cpu.write(controller("mapping.use_bank"), "B", 0)
            cpu.write(TRACKS, "BBBB", 1, 0, 0, 23)
            cpu.write(controller("tracks[0].engaged"), "B", 1)
        pair.tick()
    # Stick steps share the second byte of the activation word with
    # other track modes. Any nonzero byte means that motion has begun.
    for step, engaged, activity in product(range(3, 9), (0, 1, 2, 255), (-1, 0, 50)):
        pair.initialize(rng)
        axis = int(step in (4, 6))

        def change_magnitude(cpu):
            if cpu.read(controller("tracks[0].engaged"), "B") != (1,):
                return False
            cpu.write(controller(f"mapping.magnitude[{axis}]"), "b", 2)
            return True

        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(controller(f"mapping.x[{axis}]"), "b", 33)
            cpu.write(controller(f"mapping.y[{axis}]"), "b", -66)
            cpu.write(controller(f"mapping.magnitude[{axis}]"), "b", 77)
            cpu.write(controller(f"mapping.activity[{axis}]"), "b", activity)
            cpu.store(TRACKS, CLEAR_TRACK)
            cpu.write(TRACKS, "BBBB", 1, 0, 0, 40)
            cpu.write(controller("tracks[0].target_x"), "HHBBBB", 300, 400, 4, 4, 0, step)
            cpu.write(controller("tracks[0].ticks"), "HBB", 2, 0, engaged)
            cpu.write(controller("tracks[0].next"), "BBB", 255, 255, 4)
            if not engaged and activity > 0:
                cpu.observe = change_magnitude
        pair.tick()
        for cpu in pair.both:
            require(cpu.observe is None, "Stick step activation observed")
            active = engaged or int(activity > 0)
            require(cpu.read(controller("tracks[0].engaged"), "B") == (active,),
                    "Preserved activation byte")
            sign = -1 if step in (5, 6, 8) else 1
            position = (300+6*sign, 400-13*sign) if active else (300, 400)
            require(cpu.read(controller("tracks[0].x"), "HH") == position,
                    "Magnitude before activation")
    # Cancellation scans all motion contacts before following sticks.
    # The final state alone cannot distinguish a single index-order pass.
    for kinds in product((10, 11, 255), repeat=3):
        pair.initialize(rng)
        expected = [0] + [i for kind in (11, 10)
                          for i, value in enumerate(kinds, 1) if value == kind]

        def observe_release(cpu):
            for i in range(4):
                released, = cpu.read(controller(f"tracks[{i}].released"), "B")
                if i not in cpu.events and released == 1:
                    cpu.events.append(i)
            return len(cpu.events) == len(expected)

        for cpu in pair.both:
            cpu.events.clear()
            cpu.store(STATE, CLEAR_STATE)
            for i, kind in enumerate((5, *kinds)):
                cpu.write(controller(f"tracks[{i}]"), "BBBB", 1, 0, 0, kind)
            cpu.write(controller("tracks[0].ticks"), "H", 1)
            cpu.observe = observe_release
        pair.tick()
        for cpu in pair.both:
            require(cpu.events == expected, "Motion then follow cancellation order")
            require(cpu.read(controller("mapping.cooldown"), "B") == (30 if 10 in kinds else 0,),
                    "Stick cooldown")
            require(cpu.read(controller("mapping.motion_cooldown"), "B") ==
                    (30 if 11 in kinds else 0,),
                    "Motion cooldown")
    # The contact becomes visible just before its direct report flag.
    for index, kind, pressed in product(range(6), (32, 36), (0, 1)):
        pair.initialize(rng)
        contact = controller(f"tracks[{index}]")

        def check_button(cpu):
            active, = cpu.read(contact, "B")
            anchor, = cpu.read(controller("mapping.anchor.pressed"), "B")
            if active == anchor:
                return False
            require(active == pressed, "Publish center contact before direct report flag")
            return True

        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(STATE, "I", 1 | (pressed << 13))
            cpu.write(controller("mapping.anchor"), "BB", 1, 1-pressed)
            cpu.store(contact, CLEAR_TRACK)
            cpu.write(contact, "BBBBHH", 1-pressed, 0, 0, kind, 1024, 2048)
            cpu.observe = check_button
        pair.tick()
        for cpu in pair.both:
            require(cpu.observe is None, "Contact transition observed")
            require(cpu.read(controller("mapping.anchor.pressed"), "B") == (pressed,),
                    "Center pressed flag")
    # The source check can span a rebind. Dispatch uses the original
    # contact type, but a direct contact consumes the current delay.
    for index, kind, delay in product(range(6), (1, 3), (0, 2)):
        pair.initialize(rng)
        contact = controller(f"tracks[{index}]")

        def rebind(cpu):
            if cpu.cpu.pc != cpu.symbols["mapping_active"]:
                return False
            cpu.write(controller(f"tracks[{index}].type"), "B", 4-kind)
            cpu.write(controller(f"tracks[{index}].delay"), "B", delay)
            return True

        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(STATE, "I", 1)
            cpu.store(contact, CLEAR_TRACK)
            cpu.write(controller(f"tracks[{index}].type"), "B", kind)
            cpu.write(controller(f"tracks[{index}].delay"), "B", 5)
            cpu.observe = rebind
        pair.tick()
        waiting = kind == 1 and delay > 0
        for cpu in pair.both:
            require(cpu.observe is None, "Source check reached")
            require(cpu.read(contact, "B") == (int(not waiting),), "Original contact type")
            require(cpu.read(controller(f"tracks[{index}].delay"), "B") == (delay-int(waiting),),
                    "Current delay")
    # Panning publishes the raw coordinates before applying either bound.
    # A signed overflow also wraps to a halfword before the comparison.
    limits = (-32769, -4097, -4096, -4095, 12283, 12284, 12285, 32768)
    for x, y in product(limits, repeat=2):
        pair.initialize(rng)

        def trace_position(cpu):
            point = cpu.read(controller("tracks[0].x"), "hh")
            if not cpu.events or cpu.events[-1] != point:
                cpu.events.append(point)
            return False

        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(STATE, "I", 1)
            cpu.write(controller("mapping.filtered_x[1]"), "b", 40)
            cpu.write(controller("mapping.filtered_y[1]"), "b", -35)
            cpu.store(TRACKS, CLEAR_TRACK)
            cpu.write(TRACKS, "BBBBHH", 1, 0, 0, 23, (x-40) & 65535, (y+35) & 65535)
            cpu.write(controller("tracks[0].scale_x"), "BB", 80, 80)
            cpu.observe = trace_position
        pair.tick()
        raw = tuple((v+32768) % 65536-32768 for v in (x, y))
        final = tuple(max(-4096, min(v, 12284)) for v in raw)
        for cpu in pair.both:
            cpu.observe = None
            require(raw in cpu.events and cpu.events[-1] == final, "Pan before and after bounds")
    # A fresh release can reuse a slot with an old age. Its first
    # update publishes the reset before counting the new contact.
    for index, previous in product(range(6), (1, 4, 255, 65535)):
        pair.initialize(rng)
        contact = controller(f"tracks[{index}]")

        def first_tick(cpu):
            age, = cpu.read(controller(f"tracks[{index}].ticks"), "H")
            if age != 0:
                return False
            require(cpu.read(contact, "B") == (1,), "Activate contact before resetting age")
            return True

        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(contact, "BBBB", 0, 0, 3, 7)
            cpu.write(controller(f"tracks[{index}].ticks"), "H", previous)
            cpu.observe = first_tick
        pair.tick()
        for cpu in pair.both:
            require(cpu.observe is None, "Published zero age")
            require(cpu.read(controller(f"tracks[{index}].ticks"), "H") == (1,),
                    "First release tick")
    # Moving the right stick during the activation delay switches a
    # dual-stick contact once. Neither fixed axis follows the switch.
    for kind, invert, gate in product((20, 21, 22), (0, 1), (0, 0x80)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(TRACKS, "4B", 0, 0, 0, kind)
            cpu.write(controller("tracks[0].duration"), "B", 0x7e | invert)
            cpu.write(controller("tracks[0].delay"), "3B", 4, 0, gate)
        for activity in (-1, 0, 1, 0):
            if kind == 22 and not gate and activity > 0:
                gate = 1
            axis = int(bool(gate)) if kind == 22 else kind - 20

            def dispatch(cpu):
                if cpu.cpu.pc != cpu.symbols["track_trigger"]:
                    return False
                require(tuple(cpu.cpu.r[:3]) == (0, invert, axis), "Trigger axis and direction")
                require(cpu.read(controller("tracks[0].triggered"), "B") == (gate,),
                        "Axis switch before activation")
                return True

            for cpu in pair.both:
                cpu.write(controller("mapping.activity[1]"), "b", activity)
                cpu.observe = dispatch
            pair.tick()
            require(all(cpu.observe is None for cpu in pair.both), "Axis trigger dispatch")
    # Only an exact 1 means the clamp clipped the contact. The real
    # helper returns 0 or 1. Supply other bytes to check the comparison.
    clamp_rng = Random(0x1E07FC8)
    for kind, result in product((11, 31), (0, 1, 2, 255)):
        pair.initialize(clamp_rng)
        for cpu in pair.both:
            cpu.events.clear()
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(STATE, "I", 1 << 6)
            cpu.write(controller("mapping.motion_ticks"), "B", 1)
            cpu.write(controller("mapping.motion_dx"), "hh", 20, -10)
            cpu.store(TRACKS, CLEAR_TRACK)
            cpu.write(TRACKS, "4B4H", 1, 0, 6, kind, 4000, 4000, 4100, 4200)
            cpu.write(controller("tracks[0].ticks"), "H", 2)

            def clamp(index, *_, cpu=cpu):
                require(index == 0, "Clamp the selected motion contact")
                require(cpu.read(controller("tracks[0].x"), "HH") == (4020, 3990),
                        "Move before clamping")
                cpu.events.append(index)
                return result

            cpu.hook("track_clamp", clamp)
        pair.tick()
        clipped = result == 1
        for cpu in pair.both:
            require(cpu.events == [0], "Clamp the moving contact once")
            require(cpu.read(TRACKS, "B") == (int(not clipped),), "Motion activation after clamp")
            if kind == 11:
                require(cpu.read(controller("tracks[0].released"), "B") == (int(clipped),),
                        "Release clipped motion")
            else:
                expected = (4100, 4200) if clipped else (4020, 3990)
                require(cpu.read(controller("tracks[0].x"), "HH") == expected,
                        "Recenter clipped held motion")
                require(cpu.read(controller("tracks[0].delay"), "B") == (2 if clipped else 0,),
                        "Recenter delay")
    # Dispatch retains the selected sequence type across the cancellation
    # check. A second input check must use the newly bound source.
    for kind, cancel, held in product((40, 41, 42), (0, 1, 2), (0, 1, 2)):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.events.clear()
            cpu.store(STATE, CLEAR_STATE)
            cpu.store(TRACKS, CLEAR_TRACK)
            cpu.write(TRACKS, "BBBB", 1, 0, 5, kind)
            cpu.write(controller("tracks[0].step"), "B", 1)
            cpu.write(controller("tracks[0].ticks"), "H", 3)
            cpu.write(controller("tracks[0].cancel"), "BB", 2, 4)

            def rebind_sequence(source, *_, cpu=cpu):
                cpu.events.append(source)
                if source == 2:
                    cpu.write(controller("tracks[0].source"), "BB", 6, 41 if kind == 40 else 40)
                    return cancel
                return held

            cpu.hook("mapping_active", rebind_sequence)
        pair.tick()
        released = cancel == 1 or (kind == 42 and not held)
        waiting = kind == 41 and held == 1 and not released
        for cpu in pair.both:
            require(cpu.events == ([2] if cancel == 1 or kind == 40 else [2, 6]),
                    "Sequence input order")
            require(cpu.read(controller("tracks[0].released"), "B") == (int(released),),
                    "Sequence cancellation")
            age = 3 if released else 0 if waiting else 4
            require(cpu.read(controller("tracks[0].ticks"), "H") == (age,),
                    "Sequence age after rebind")
    # The source lookup normally returns 0 or 1. Inject other register
    # values to distinguish an exact press from a nonzero or masked result.
    for result in (0, 1, 2, 255, 256, 257):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.events.clear()
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(TRACKS, "4B", 0, 0, 6, 7)
            cpu.write(controller("tracks[0].ticks"), "H", 4)

            def release_source(source, *_):
                require(source == 6, "Release input source")
                return result

            cpu.hook("mapping_active", release_source)
        pair.tick()
        started = int(result != 1)
        for cpu in pair.both:
            require(cpu.read(TRACKS, "B") == (started,), "Only an exact press cancels a release")
            require(cpu.read(controller("tracks[0].ticks"), "H") == (started,),
                    "First tick after release")
    return pair.results()


def test_output(elf, app):
    pair = FramePair(elf, app, OUTPUT, FRAME_END, "flashplay_output", Profile)
    # The extracted stage takes the touch report of the frame as an argument.
    report = STACK+24
    pair.windows += ((DELAY, 1), (report, 17))
    rng = Random(OUTPUT)
    for cpu in pair.both:
        def notify(address, length, *_, cpu=cpu):
            cpu.events.append(cpu.load(address, length))

        cpu.hook("att_notify_input", notify)
        cpu.hook("att_notify_touch", notify)

    def run_output():
        pair.factory.cpu.set_reg(9, CONTROLLER)
        # The loop also keeps the offsets of these two members in registers.
        pair.factory.cpu.set_reg(7, field("Controller.mapping.motion_cooldown"))
        pair.factory.cpu.set_reg(15, field("Controller.mapping.anchor"))
        pair.factory.call(OUTPUT)
        pair.rebuilt.call("flashplay_output", report)
        pair.check("flashplay_output")

    for mode, lock, direct, alternate, count in product((0, 1, 2, 3, 4), (0, 1, 2), (0, 1, 255),
                                                        (0, 1), (0, 2, 5, 6)):
        pair.initialize(rng)
        fill = rng.randbytes(17)
        idle = rng.choice((0, 1, 600, 601, 602, 65535))
        delay = rng.choice((0, 0, 1))
        for cpu in pair.both:
            cpu.write(controller("mapping.output"), "B", mode)
            cpu.write(controller("mapping.anchor"), "B", lock)
            cpu.write(controller("mapping.direct_ticks"), "B", direct)
            cpu.write(controller("le_outstanding"), "BB", 0, alternate)
            cpu.write(controller("le_idle"), "H", idle)
            cpu.write(DELAY, "B", delay)
            cpu.store(controller("mapping.contacts"), bytes(36))
            cpu.store(report, fill)
            for i in range(6):
                cpu.write(controller(f"tracks[{i}]"), "BBBB", i < count, 1, i, 32 if i % 2 else 1)
                cpu.write(controller(f"mapping.contacts[{i}]"), "B", i*4)
                cpu.write(controller(f"previous_active[{i}]"), "B", i < count)
        run_output()

    # Idle recovery also runs with a full notification queue. The old
    # count is tested before increment, including when it wraps.
    idle_rng = Random(0x7394)
    for idle, pending in product((600, 601, 65535), (1, 5, 255)):
        pair.initialize(idle_rng)
        for cpu in pair.both:
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(controller("le_outstanding"), "B", pending)
            cpu.write(controller("le_idle"), "H", idle)
            cpu.store(controller("previous_active"), bytes(6))
            for i in range(6):
                cpu.write(controller(f"mapping.contacts[{i}]"), "B", i << 2)
            cpu.store(report, bytes(17))
            cpu.write(DELAY, "B", 0)
        run_output()
        require(pair.factory.read(controller("le_idle"), "H") == (601 if idle == 600 else 0,),
                "Reset the idle counter on the frame after 601")
        require(pair.factory.read(controller("le_outstanding"), "B") ==
                (pending if idle == 600 else 0,),
                "Release the outstanding report count after inactivity")

    # Report construction can span a mode or phase change. The direct
    # notification uses the earlier phase and touch uses the later one.
    for mode, phase, updated, next_phase in product((0, 1), (0, 1), range(5), (0, 1)):
        pair.initialize(rng)

        def change_mode(cpu):
            if cpu.read(report+field("TouchReport.count"), "B") != (1,):
                return False
            cpu.write(controller("mapping.output"), "B", updated)
            cpu.write(controller("touch_alternate"), "B", next_phase)
            return True

        for cpu in pair.both:
            cpu.events.clear()
            cpu.write(controller("mapping.output"), "B", mode)
            cpu.write(controller("mapping.anchor"), "B", 0)
            cpu.write(controller("mapping.direct_ticks"), "B", 0)
            cpu.write(controller("le_outstanding"), "BB", 0, phase)
            cpu.write(controller("interrupt_state"), "B", 1)
            cpu.write(DELAY, "B", 0)
            cpu.store(controller("mapping.contacts"), bytes(36))
            cpu.store(report, bytes(17))
            for i in range(6):
                cpu.write(controller(f"tracks[{i}]"), "BBBB", i == 0, 1, i, 1)
                cpu.write(controller(f"mapping.contacts[{i}]"), "B", i*4)
            cpu.observe = change_mode
        run_output()
        require(all(cpu.observe is None for cpu in pair.both), "Contact count published")
        sizes = [20] if mode == 1 and not phase else []
        if updated != 1 or next_phase:
            sizes.append(16)
        require([len(data) for data in pair.factory.events] == sizes, "Output phase sampling")
    return pair.results()


def test_frame(elf, app):
    pair = FramePair(elf, app, FRAME, FRAME_END, "flashplay_frame", Profile)
    # The extracted stage starts with the input record at the top of the stack.
    snapshot = pair.factory.call_stack
    pair.windows += (*((address, 4) for address in FEEDBACK), (at("board", "left"), 2),
                     (DELAY, 1), (snapshot, size("FlashplayInput")))
    rng = Random(FRAME)
    for cpu in pair.both:
        def notify(address, length, *_, cpu=cpu):
            # Only the declared contacts and count are initialized. Compare
            # the unused bytes separately, on identical scratch in compare_output.
            if length == size("TouchReport"):
                count, = cpu.read(address+field("TouchReport.count"), "B")
                require(1 <= count <= 3, "Contact count")
                cpu.events.append((count, cpu.load(address, count*5)))
            else:
                cpu.events.append(cpu.load(address, length))

        cpu.hook("att_notify_input", notify)
        cpu.hook("att_notify_touch", notify)

    for direct, state, enabled, kind, source in product((0, 1), (0, 1, 2), (0, 1, 255),
                                                         (0, 1, 2), (0, 13, 31, 32, 63, 255)):
        pair.initialize(rng)
        output = rng.randrange(3)
        for cpu in pair.both:
            cpu.write(controller("le_outstanding"), "B", 0)
            cpu.write(controller("flashplay_length"), "B", 1)
            cpu.write(controller("interrupt_state"), "B", 1)
            cpu.write(controller("peer_state"), "B", state)
            cpu.write(controller("mapping_mode"), "B", direct)
            cpu.write(controller("feedback"), "B5B5B5B", enabled, source, kind, 123, 5, 1,
                      2, 1, 24, 10, 2, 7, 0, 30, 2, 0)
            cpu.store(MAPPING, EMPTY_PROFILE)
            cpu.write(AXES, "B8xB", 10, 13)
            cpu.write(at("mapping", "buttons"), "4B", 0, 1, 65, 185)
            cpu.store(STATE, CLEAR_STATE)
            cpu.write(controller("mapping.output"), "B", output)
            cpu.store(controller("mapping.priority"), NO_PRIORITY)
            cpu.store(CHORDS, NO_CHORDS)
            cpu.write(DELAY, "B", 0)
        for tick in range(6):
            sample = rng.randbytes(24)
            for cpu in pair.both:
                cpu.store(controller("sample"), sample)
            pair.tick(snapshot)

    # The motor selection is latched before the duration is published.
    # The level is sampled once, between duration and the two outputs.
    for slot, mode, motor, change in product(range(3), (0, 1), (0, 1, 2, 3),
                                             ("duration", "left", "clear")):
        pair.initialize(rng)
        binding = controller(f"feedback.bindings[{slot}]")
        clear = change == "clear"

        def trace_feedback(cpu):
            state = feedback(cpu)
            if cpu.events and cpu.events[-1] == state:
                return False
            cpu.events.append(state)
            if change == "duration" and state == (7, 32, 33):
                cpu.write(binding+field("FeedbackBinding.level"), "BBB",
                          91, 8, 2 if motor != 2 else 1)
            if change == "left" and state[1] != 32:
                cpu.write(binding+field("FeedbackBinding.level"), "B", 92)
            return False

        for cpu in pair.both:
            cpu.write(controller("flashplay_length"), "B", 0)
            cpu.write(controller("interrupt_state"), "B", 0)
            cpu.write(controller("peer_state"), "B", 1)
            cpu.write(controller("mapping_mode"), "B", 1)
            cpu.write(controller("feedback_buttons"), "I", int(clear))
            cpu.store(controller("feedback"), NO_FEEDBACK)
            cpu.write(binding, "5B", 0, mode, 90, 7, motor)
            cpu.write(controller("sample.buttons"), "I", int(not clear))
            set_feedback(cpu, int(not clear), 32, 33)
            cpu.observe = trace_feedback
        pair.tick(snapshot)
        level = 0 if clear else 91 if change == "duration" else 90
        levels = bytes((0 if motor == 2 else level, 0 if motor == 1 else level))
        for cpu in pair.both:
            cpu.observe = None
            require(cpu.load(at("board", "left"), 2) == levels, "Feedback binding handoff")

    # Acquire the previous mask before sampling the newly published one.
    for bit in (0, 4, 13, 30):
        pair.initialize(rng)
        previous = (0x69372480 + (bit << 16)) & ~(1 << bit)

        def update_buttons(cpu):
            if previous not in cpu.cpu.r:
                return False
            cpu.write(INPUT, "I", 1 << bit)
            return True

        for cpu in pair.both:
            require(previous not in cpu.cpu.r, "Unambiguous previous mask")
            cpu.write(controller("flashplay_length"), "B", 0)
            cpu.write(controller("interrupt_state"), "B", 0)
            cpu.write(controller("peer_state"), "B", 1)
            cpu.write(controller("mapping_mode"), "B", 1)
            cpu.write(controller("feedback_buttons"), "I", previous)
            cpu.store(controller("feedback"), NO_FEEDBACK)
            cpu.write(controller("feedback.bindings"), "5B", bit, 0, 90, 7, 0)
            cpu.write(controller("sample.buttons"), "I", 0)
            set_feedback(cpu, 0, 0, 0)
            cpu.observe = update_buttons
        pair.tick(snapshot)
        for cpu in pair.both:
            require(cpu.observe is None, "Previous mask sampled")
            require(cpu.load(at("board", "left"), 2) == bytes((90, 90)), "Newly published button")

    # Refresh the sample after its axes have been captured and inspect
    # the previous input while the new snapshot is still under construction.
    for cpu in pair.both:
        def refresh(dst, src, length, *rest, cpu=cpu):
            result = cpu.copy(dst, src, length, *rest)
            if src == cpu.at(controller("sample.axes")):
                require(length == 4 and cpu.load(INPUT, 16) == bytes([0xcc])*16,
                        "Early input publish")
                cpu.write(controller("sample.axes"), "4B", 9, 9, 9, 9)
                cpu.write(controller("sample.triggers"), "2B", 5, 6)
            return result

        cpu.hook(MEMCPY, refresh)
        cpu.store(INPUT, bytes([0xcc])*16)
        cpu.write(controller("peer_state"), "B", 2)
        cpu.write(controller("sample.axes"), "4B", 1, 2, 3, 4)
        cpu.write(controller("sample.triggers"), "2B", 0, 0)
    pair.tick(snapshot)
    for cpu in pair.both:
        require(cpu.load(controller("flashplay_input.axes"), 6) == bytes(range(1, 7)),
                "Axes precede triggers")
    return pair.results()
