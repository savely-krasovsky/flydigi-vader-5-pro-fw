"""Compare Flashplay contact movement and the first ticks after a release."""

from itertools import product
from random import Random

from addresses import at, field, size
from board import controller
from machine import require
from test_diff_track import MAPPING, STATE, TRACKS, TrackPair


def test_follow(elf, app):
    rng = Random(0x1E07CF6)
    pair = TrackPair(elf, app)
    levels = (-128, -1, 0, 1, 2, 16, 27, 29, 30, 31, 114, 115, 116, 127)
    ticks = (0, 1, 2, 3, 4, 5, 6, 30, 31, 254, 255, 256)
    for axis, time, level in product(range(3), ticks, levels):
        index = rng.randrange(6)
        track = controller(f"tracks[{index}]")
        pair.initialize(rng)
        active = rng.choice((0, 1, 1, 2))
        delay = rng.choice((0, 0, 1, 3))
        pulse = rng.choice((0, 1, 6, 7, 10, 12, 13, 255))
        enabled = rng.choice((0, 1, 1, 1, 255))
        mode, button = rng.randrange(2), rng.randrange(2)
        ramp = rng.choice((0, 1, 2, 5, 255))
        threshold = rng.choice((0, 30, 115))
        followed = rng.randrange(2)
        modifier = rng.choice((0, 1, 255))
        for cpu in pair.both:
            cpu.write(at("mapping", f"axes[{axis}].ramp"), "BBBB", ramp, mode, 0, threshold)
            cpu.write(STATE, "I", button)
            cpu.write(controller("mapping.bank"), "I", button ^ 1)
            cpu.write(controller("mapping.modifier"), "B", modifier)
            cpu.write(controller("mapping.use_bank"), "B", mode)
            cpu.write(controller("mapping.pulse_ticks"), "B", pulse)
            cpu.write(controller(f"mapping.active_ticks[{axis}]"), "B", enabled)
            cpu.write(controller(f"mapping.activity[{axis}]"), "b", level)
            cpu.write(track, "B", active)
            cpu.write(track + field("MotionTrack.ticks"), "HB", time, delay)
            cpu.write(track + field("MotionTrack.followed"), "B", followed)
        pair.call("track_follow", index, axis)
        pair.call("track_ease", index, axis)
    for kind, invert, time, down, level in product((23, 24), (0, 1, 2), ticks, (0, 1), levels):
        axis, index = rng.randrange(3), rng.randrange(6)
        track = controller(f"tracks[{index}]")
        pair.initialize(rng)
        threshold = rng.choice((0, 1, 30, 75, 120, 122, 255))
        engaged = rng.choice((0, 0, 0, 1, 2))
        direction = rng.choice((10, 14))
        gate, mode = rng.randrange(2), rng.randrange(2)
        aux = rng.randrange(4)
        mask = down | (2 << aux)
        delay = int(time == 1 and level == 31)
        for cpu in pair.both:
            cpu.write(at("mapping", f"axes[{axis}]"), "B", direction)
            cpu.write(at("mapping", f"axes[{axis}].threshold"), "B", gate)
            cpu.write(controller("mapping.bank" if mode else "mapping.buttons"), "I", mask)
            cpu.write(controller("mapping.use_bank"), "BBBBBBB", mode, 1, 10, 2, 128, 3, 255)
            cpu.write(controller(f"mapping.magnitude[{axis}]"), "b", level)
            cpu.write(controller(f"mapping.activity[{axis}]"), "b", level)
            cpu.write(track + field("MotionTrack.source"), "BB", 0, kind)
            cpu.write(track + field("MotionTrack.threshold"), "B", threshold)
            cpu.write(track + field("MotionTrack.ticks"), "HBB", time, delay, engaged)
            cpu.write(track + field("MotionTrack.held_magnitude"), "b", level)
        pair.call("track_trigger", index, invert, axis)
        if not down and not delay and (time > 5 or level < 30):
            require(pair.factory.read(track, "BBBB") == (0, 1, 255, 255), "End of motion")

    def change_gain(cpu):
        if cpu.read(controller("tracks[0].x"), "H") == (0,):
            return False
        cpu.write(controller("tracks[0].scale_y"), "B", scale)
        return True

    for scale, mode in product((0, 8, 255), ("follow", "ease", "trigger")):
        for cpu in pair.both:
            cpu.store(MAPPING, bytes(size("Mapping")))
            cpu.store(STATE, bytes(size("MappingState")))
            cpu.store(TRACKS, bytes(size("MotionTrack")))
            cpu.write(STATE, "I", 1)
            cpu.write(controller("mapping.active_ticks"), "B", 1)
            for sticks in ("x", "filtered_x"):
                cpu.write(controller(f"mapping.{sticks}"), "b2xb2xb", 48, 64, 80)
            cpu.write(TRACKS, "B", mode != "follow")
            cpu.store(controller("mapping.auxiliary"), b"\xff\0" * 3)
            cpu.write(controller("tracks[0].target_x"), "HHBB", 1000, 1000, 4, 4)
            cpu.write(controller("tracks[0].ticks"), "HBB", 6, mode == "follow", 1)
            cpu.observe = change_gain
        if mode == "follow":
            pair.call("track_follow", 0, 0)
        elif mode == "ease":
            pair.call("track_ease", 0, 0)
        else:
            pair.call("track_trigger", 0, 0, 0)
        require(all(cpu.observe is None for cpu in pair.both), "Horizontal update")
        gain = 4 if mode == "trigger" else scale
        require(pair.factory.read(controller("tracks[0].x"), "HH") == (1048, 1000 + 16 * gain),
                "Trigger retains the selected gain while follow and ease sample it again")

    def release_trigger(cpu):
        if cpu.read(controller("tracks[0].engaged"), "B") != (1,):
            return False
        cpu.write(controller("tracks[0].engaged"), "B", 0)
        return True

    # Threshold crossing publishes the gate. The age override can set
    # it a second time if an intervening event clears it.
    for time, threshold in product((29, 30, 31, 255), (1, 30, 60, 120, 255)):
        for cpu in pair.both:
            cpu.store(MAPPING, bytes(size("Mapping")))
            cpu.store(STATE, bytes(size("MappingState")))
            cpu.store(TRACKS, bytes(size("MotionTrack")))
            cpu.write(STATE, "I", 1)
            cpu.write(controller("mapping.x"), "b2xb2xb", 60, -30, 125)
            cpu.write(controller("tracks[0].type"), "B", 24)
            cpu.write(controller("tracks[0].threshold"), "B", threshold)
            cpu.write(controller("tracks[0].ticks"), "H", time)
            cpu.observe = release_trigger
        pair.call("track_trigger", 0, 0, 0)
        require(all(cpu.observe is None for cpu in pair.both), "First threshold crossing")
        require(pair.factory.read(controller("tracks[0].engaged"), "Bx3b") ==
                (time > 30, 60, -30, 125),
                "Threshold gate at the hold boundary")

    # A miss does not clear the gate. A press arriving as the threshold
    # is clamped survives for the next sample, but cannot supply motion
    # to the current sample until the hold time has elapsed.
    def press_during_clamp(cpu):
        if cpu.read(controller("tracks[0].threshold"), "B") != (limit,):
            return False
        cpu.write(controller("tracks[0].engaged"), "B", 1)
        return True

    for threshold, time, delta in product((1, 255), (0, 30, 31), (-1, 0, 1)):
        limit = 30 if threshold == 1 else 120
        magnitude = limit + delta
        for cpu in pair.both:
            cpu.store(MAPPING, bytes(size("Mapping")))
            cpu.store(STATE, bytes(size("MappingState")))
            cpu.store(TRACKS, bytes(size("MotionTrack")))
            cpu.write(STATE, "I", 1)
            cpu.write(controller("mapping.x"), "b2xb2xb", 60, -30, magnitude)
            cpu.write(controller("tracks[0].type"), "B", 24)
            cpu.write(controller("tracks[0].threshold"), "B", threshold)
            cpu.write(controller("tracks[0].ticks"), "H", time)
            cpu.observe = press_during_clamp
        pair.call("track_trigger", 0, 0, 0)
        require(all(cpu.observe is None for cpu in pair.both), "Threshold clamp")
        held = (60, -30, magnitude) if delta > 0 or time > 30 else (0, 0, 0)
        require(pair.factory.read(controller("tracks[0].engaged"), "Bx3b") == (1, *held),
                "Pending gate and retained motion at a clamped threshold")

    def replace_delta(cpu, x, y, *_):
        # Simulate another sample arriving during the magnitude calculation.
        cpu.events.append(("delta", x & 0xffff, y & 0xffff))
        cpu.write(controller("tracks[0].dx"), "2hH", -357, 421, 36)
        return 150

    for cpu in pair.both:
        cpu.hook(cpu.symbols["axis_magnitude"],
                 lambda *args, cpu=cpu: replace_delta(cpu, *args))
    for trigger, level, time in product((False, True), (114, 115, 127), (6, 254, 255)):
        for cpu in pair.both:
            cpu.store(MAPPING, bytes(size("Mapping")))
            cpu.store(STATE, bytes(size("MappingState")))
            cpu.store(TRACKS, bytes(size("MotionTrack")))
            cpu.write(STATE, "I", 1)
            cpu.write(controller("mapping.active_ticks"), "B", 1)
            for sticks in ("x", "filtered_x"):
                cpu.write(controller(f"mapping.{sticks}"), "b2xb2xb", 60, -30, level)
            cpu.write(TRACKS, "B", 1)
            cpu.write(controller("tracks[0].dx"), "2hHBB", 90, -120, time, 0, 1)
        if trigger:
            pair.call("track_trigger", 0, 0, 0)
            delta, ticks = (85, -105), 37
        else:
            pair.call("track_ease", 0, 0)
            delta, ticks = (87, -111), time + 1 if time < 255 else 36
        require(pair.factory.events == [("delta", 90, 0xff88)], "Previous sample magnitude")
        if level >= 115:
            delta = (60, -30)
        require(pair.factory.read(controller("tracks[0].dx"), "2hH") == (*delta, ticks),
                "Retained delta and per-mode tick update")
    def select(cpu, query, source):
        cpu.events.append((query, source))
        return status

    for cpu in pair.both:
        cpu.hook(cpu.symbols["mapping_bank"],
                 lambda source, *_, cpu=cpu: select(cpu, "bank", source))
        cpu.hook(cpu.symbols["mapping_active"],
                 lambda source, *_, cpu=cpu: select(cpu, "control", source))

    # Following a modifier uses the selected bank directly. The movement
    # paths test the result byte for the pressed value, exactly one.
    for bank, status, modifier in product((0, 1, 2), (0, 1, 2, 255), (3, 255)):
        for cpu in pair.both:
            cpu.store(MAPPING, bytes(size("Mapping")))
            cpu.store(STATE, bytes(size("MappingState")))
            cpu.store(TRACKS, bytes(size("MotionTrack")))
            cpu.write(at("mapping", "axes[0].delay"), "B", 1)
            cpu.write(controller("mapping.filtered_x"), "b5xb2xB", 60, 80, 1)
            cpu.write(controller("mapping.modifier"), "B", modifier)
            cpu.write(controller("mapping.use_bank"), "B", bank)
            cpu.write(TRACKS, "B3xH2xH2xB", 1, 100, 100, 4)
        pair.call("track_follow", 0, 0)
        query = "bank" if bank == 1 else "control"
        require(pair.factory.events == ([(query, modifier)] if modifier == 3 else []),
                "Follow modifier dispatch")
        expected = 110 if modifier == 3 and status == 1 else 130
        require(pair.factory.read(controller("tracks[0].x"), "H") == (expected,), "Modifier scale")

    for status in (0, 1, 2, 255):
        for cpu in pair.both:
            cpu.store(TRACKS, bytes(size("MotionTrack")))
            cpu.write(TRACKS, "B1xB", 1, 3)
            cpu.write(controller("tracks[0].ticks"), "H", 1)
        pair.call("track_trigger", 0, 0, 0)
        require(pair.factory.read(controller("tracks[0].released"), "B") == (status != 1,),
                "Trigger release")
    return pair.results()
