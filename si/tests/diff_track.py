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

    release_trace = None
    rebind = None
    observe = None

    def run(self, count):
        if self.release_trace is None and not self.rebind and self.observe is None:
            return super().run(count)
        steps = super().run(1)
        if self.observe is not None and self.observe(self):
            self.observe = None
        flags = self.read(TRACKS, "4B")
        if self.rebind and flags[1]:
            self.write(TRACKS, "4B", 1, 0, 23, self.rebind.pop(0))
        if self.release_trace is not None and (not self.release_trace or flags != self.release_trace[-1]):
            self.release_trace.append(flags)
        return steps

    def adjust(self, dst, size, *_):
        require(size in (1, 2), "Motion adjustment length")
        self.events.append(self.adjustment[:size])
        self.store(dst, self.adjustment[:size])
        return 1


class TrackPair(KernelPair):
    def __init__(self, elf, app, model=Profile):
        super().__init__(elf, app, WINDOWS, model)

    def check(self, name):
        super().check(name)
        require(self.factory.events == self.rebuilt.events, f"{name}: contact events {self.factory.events} != {self.rebuilt.events}")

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


class StepProfile(Profile):
    ordered_windows = ((STEPS, 60 * 8), (TRACKS, 6 * 36))
    trace_zero_drag = False

    def run(self, count):
        if not self.trace_zero_drag:
            return super().run(count)
        # Predicated instructions can advance PC without executing. Both
        # nonzero axis shifts clear Z and the zero quotient sets it again.
        zero = 1 << 2
        form, _ = self.cpu.decode(self.cpu.pc)
        before = self.cpu.get_reg("psr")
        steps = super().run(1)
        if form == "div.s.rrr" and not before & zero and self.cpu.get_reg("psr") & zero:
            self.events.append("zero quotient")
        return steps


def drag_delta(distance, duration):
    magnitude = abs(distance) * 32 // duration if duration else 0
    return -magnitude if distance < 0 else magnitude


def compare(elf, app):
    rng = Random(0x1E07412)
    pair = TrackPair(elf, app, StepProfile)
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
    pair.initialize(rng)
    for cpu in pair.both:
        cpu.write(MOTION, "8B", 4, 11, 10, 20, 45, 46, 47, 48)
        cpu.adjustment = b"\x80\x7f"

        def sample(dst, size, *args, machine=cpu):
            require(machine.read(TRACKS, "4B2H") == (0, 0, 4, 11, 320, 640),
                    "Contact is positioned before jitter")
            machine.write(MOTION+4, "4B", 5, 6, 7, 8)
            return machine.adjust(dst, size, *args)

        cpu.hook(RANDOM, sample)
    slot = pair.call("track_start_motion", 0x1E07558, 0, 3, result=True)
    require(slot == 0 and pair.factory.read(TRACKS+4, "4H4B") == (304, 655, 304, 655, 5, 6, 7, 8),
            "Scale and curve are read after the sample")
    for cpu in pair.both:
        cpu.hook(RANDOM, cpu.adjust)
    pair.call("track_release", 0x1E074A4, slot)
    require(pair.call("track_start_motion", 0x1E07558, 0, 3, result=True) == 1,
            "Pending release blocks reuse")
    for cpu in pair.both:
        cpu.write(TRACKS+1, "B", 0)
    require(pair.call("track_start_motion", 0x1E07558, 0, 3, result=True) == 0,
            "Acknowledged release frees the first slot")

    # A contact leaves the report before it gives up its binding. The
    # release latch is the last write, consumed by the next report.
    for cpu in pair.both:
        cpu.write(TRACKS, "4B", 1, 0, 23, 11)
        cpu.release_trace = []
    pair.call("track_release", 0x1E074A4, 0)
    for cpu in pair.both:
        require(cpu.release_trace == [(1, 0, 23, 11), (0, 0, 23, 11), (0, 0, 23, 255),
                                      (0, 0, 255, 255), (0, 1, 255, 255)],
                f"Contact release order {cpu.release_trace}")
        cpu.release_trace = None

    # The public release slot is one unsigned byte. Values outside the six
    # live contacts must not alias a slot, including signed end markers.
    for ordinal in (6, 7, 127, 128, 254, 255):
        pair.initialize(rng, 6)
        before = pair.factory.load(CONTROLLER, 6712)
        pair.call("track_release", 0x1E074A4, ordinal)
        require(pair.factory.load(CONTROLLER, 6712) == before, "Ignore invalid contact indices")

    def step_reset(cpu):
        active, ticks, delay, engaged = cpu.read(TRACKS, "B19xHBB")
        state = (active, ticks, delay, engaged)
        if not cpu.events or cpu.events[-1] != state:
            cpu.events.append(state)
        return ticks == delay == engaged == 0

    for duration, kind in product((0, 1, 3, 255), (0, 2, 3)):
        for cpu in pair.both:
            cpu.write(STEPS, "3B2b3B", kind, 3, 7, -128, 127, duration, 12, 255)
            cpu.write(TRACKS, "B19xHBB", 1, 771, 14, 1)
            cpu.observe = step_reset
            cpu.trace_zero_drag = duration == 0
        pair.call("track_load_step", 0x1E074C8, 0, 0)
        for cpu in pair.both:
            cpu.trace_zero_drag = False
        expected = [(1, 771, 14, 1), (0, 771, 14, 1), (0, 771, 0, 0), (0, 0, 0, 0)]
        if kind == 2 and duration == 0:
            expected.extend(["zero quotient"] * 2)
        require(pair.factory.events == expected, "Clear activation and age before both drag divisions")

    for index, step, kind in product(range(6), (0, 1, 17, 59, 60, 127, 255), (0, 1, 2, 3, 7, 255)):
        pair.initialize(rng)
        if step < 60:
            duration = rng.randrange(1, 256)
            for cpu in pair.both:
                cpu.write(STEPS+8*step, "BBBBBB", kind, 0, 255, 128, 127, duration)
        pair.call("track_load_step", 0x1E074C8, index, step)
    # Both callers sign-extend the first or next step byte. Negative
    # ordinals, including the end marker, must release the contact.
    for ordinal in (-128, -2, -1):
        for cpu in pair.both:
            cpu.write(TRACKS, "4B", 1, 0, 5, 40)
        pair.call("track_load_step", 0x1E074C8, 0, ordinal & 0xffffffff)
        require(pair.factory.read(TRACKS, "4B") == (0, 1, 255, 255), "Signed end marker")
    # Test every duration byte. Signed deltas truncate toward zero.
    # At zero duration the PI32v2 emulator reports zero on both axes.
    # The physical core's divide exception behavior remains untested.
    for duration, (dx, dy) in product(range(256), ((-128, 127), (1, -1), (0, 0))):
        for cpu in pair.both:
            cpu.write(STEPS, "3B2b3B", 2, 3, 7, dx, dy, duration, 9, 255)
        pair.call("track_load_step", 0x1E074C8, 0, 0)
        expected = drag_delta(dx, duration), drag_delta(dy, duration)
        require(pair.factory.read(TRACKS + 16, "2h") == expected, "Per-tick drag displacement")

    for first, source, kind in product(range(7), (0, 1, 239, 240, 241, 242, 243, 255), (0, 10, 11, 13, 255)):
        pair.initialize(rng, first)
        for cpu in pair.both:
            for i in range(3):
                cpu.write(MAPPING+16+i*9, "B", kind)
        pair.call("track_start_axis", 0x1E07A68, source)
        require(bool(pair.factory.events) == (240 <= source <= 242 and kind == 10 and first < 6),
                "Only follow tracks add position jitter")
    return pair.results()


def compare_actions(elf, app):
    pair = TrackPair(elf, app)
    rng = Random(0x1E07608)
    sources = (-16, 0, 6, 13, 24, 36, 43)

    def press(source):
        pair.call("mapping_press", 0x1E07608, source & 0xffffffff, budget=22000)

    for short, kind, first, lock in product((0, 1), (*range(53), 128, 255), (0, 1, 5, 6), (0, 1)):
        pair.initialize(rng, first)
        source = rng.choice(sources)
        row = rng.randrange(60 if short else 15)
        data = bytearray(b"\xff"*900)
        if short:
            step = rng.choice((0, 1, 59, 60, 255))
            data[163+row*4:167+row*4] = bytes((source & 255, kind, step, 8))
            if step < 60:
                data[403+step*8:411+step*8] = bytes((2, 4, 240, 0x80, 0x7f, 4, 2, 255))
        else:
            data[43+row*8:51+row*8] = bytes((source & 255, kind, 5, 21, 255, 128, rng.randrange(8), 6))
        previous = rng.choice((11, 13, 23, 24, 30, 31, 33, 34, 35, 41))
        for cpu in pair.both:
            cpu.store(MAPPING, data)
            cpu.write(STATE+70, "B", lock)
            cpu.write(STATE+134, "B", 1)
            if first:
                cpu.write(TRACKS+2, "BB", source & 255, previous)
                cpu.write(TRACKS+34, "B", row)
        press(source)
    for stop in (False, True):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(MAPPING, b"\xff"*900)
            cpu.store(BUTTONS, bytes((6, 1, 10, 20, 6, 0 if stop else 2, 12, 22)))
            cpu.store(MOTION, bytes((6, 15))+bytes(6))
            cpu.write(STATE+45, "B", 0)
        press(6)
        require(pair.factory.read(TRACKS+3, "B") == (1,), "First matching binding")
        require(pair.factory.read(TRACKS+39, "B") == ((255,) if stop else (2,)), "Second binding")
        require(pair.factory.read(STATE+45, "B") == (int(not stop),), "Disabled entry ends both scans")
    for _ in range(200):
        pair.initialize(rng)
        data = bytearray(b"\xff"*900)
        for i in range(12):
            data[163+i*4:167+i*4] = bytes((rng.randrange(3), rng.choice((0, 1, 3, 4, 5, 40, 51)), i, 6))
            data[43+i*8:51+i*8] = bytes((rng.randrange(3), rng.randrange(14, 37))) + rng.randbytes(6)
        for cpu in pair.both:
            cpu.store(MAPPING, data)
            cpu.write(STATE+70, "B", 0)
            cpu.write(STATE+134, "B", 1)
        for source in (0, 1, 2):
            press(source)

    # Reassign the same contact as soon as the report consumes each
    # release. A held motion checks the three owners in sequence.
    pair.initialize(rng, 1)
    for cpu in pair.both:
        cpu.store(MAPPING, b"\xff"*900)
        cpu.write(MOTION, "8B", 6, 31, 5, 21, 255, 128, 7, 6)
        cpu.write(TRACKS, "4B", 1, 0, 23, 11)
        cpu.rebind = [31, 34]
    press(6)
    for cpu in pair.both:
        require(not cpu.rebind and cpu.read(TRACKS, "4B") == (0, 1, 255, 255),
                "Held motion releases each new owner")
        require(cpu.read(TRACKS+36+3, "B") == (31,) and cpu.read(TRACKS+36+22, "B") == (2,),
                "New contact waits for the previous release")

    # A sequence claims the slot before sampling the binding again. Model a
    # profile replacement between that write and publication of the owner.
    for kind, next_kind, row in product((40, 41, 42), (40, 42), (0, 29, 59)):
        pair.initialize(rng)

        def reassign(cpu):
            if cpu.read(TRACKS, "B") != (0,):
                return False
            cpu.write(BUTTONS + row * 4, "4B", 13, next_kind, 5, 21)
            return True

        for cpu in pair.both:
            cpu.store(MAPPING, b"\xff" * 900)
            cpu.write(BUTTONS + row * 4, "4B", 6, kind, 2, 7)
            cpu.write(STEPS + 5 * 8, "8B", 1, 4, 7, 0, 0, 1, 2, 33)
            cpu.write(TRACKS, "4B", 1, 0, 255, 255)
            cpu.observe = reassign
        press(6)
        require(pair.factory.read(TRACKS, "4B2H") == (0, 0, 13, next_kind, 128, 224),
                "Sequence reads the current owner after claiming the slot")
        require(pair.factory.read(TRACKS + 30, "BB2xB") == (33, 21, row),
                "Replacement binding selects the first step and cancellation rule")


    # The last slot becomes a centered contact. Check that each coordinate
    # and gain becomes visible separately, before the previous timing clears.
    center = TRACKS + 5 * 36

    def center_state(cpu):
        values = cpu.read(center + 4, "4H3B")
        if not cpu.events or values != cpu.events[-1]:
            cpu.events.append(values)
        return values[-1] == 0

    for row in (0, 7, 14):
        pair.initialize(rng)
        for cpu in pair.both:
            cpu.store(MAPPING, b"\xff" * 900)
            cpu.write(MOTION + row * 8, "8B", 6, 27, 5, 21, 1, 2, 3, 4)
            cpu.write(STATE + 70, "B", 0)
            cpu.write(STATE + 134, "B", 1)
            cpu.write(center + 4, "4H3B", 0, 0, 0, 0, 0, 0, 1)
            cpu.observe = center_state
        press(6)
        expected = (4096, 4096, 4096, 4096, 32, 32)
        require(pair.factory.events[:7] == [expected[:n] + (0,) * (6 - n) + (1,) for n in range(7)],
                "Center publishes position before individual gains")
        require(pair.factory.events[7] == expected + (0,), "Center clears timing after both gains")
    return pair.results()
