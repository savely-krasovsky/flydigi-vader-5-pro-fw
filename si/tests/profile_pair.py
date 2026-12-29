"""What the comparisons of single functions of si/apps/gamepad/profile share."""

from addresses import at, size
from board import CONTROLLER, CONTROLLER_SIZE, controller
from machine import Machine, require
from test_diff_kernel import KernelPair

RANDOM = 0x1DFF040
MAPPING = at("mapping")
TRACKS = controller("tracks")
MOTION = at("mapping", "motion")
BUTTONS = at("mapping", "buttons")
STEPS = at("mapping", "steps")
STATE = controller("mapping")
PROFILE = size("mapping")
WINDOWS = ((MAPPING, PROFILE), (CONTROLLER, CONTROLLER_SIZE))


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
        if self.release_trace is not None and flags not in self.release_trace[-1:]:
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
        require(self.factory.events == self.rebuilt.events,
                f"{name}: contact events {self.factory.events} != {self.rebuilt.events}")

    def initialize(self, rng, first=0):
        data = rng.randbytes(CONTROLLER_SIZE)
        profile = rng.randbytes(PROFILE)
        for cpu in self.both:
            cpu.store(CONTROLLER, data)
            cpu.store(MAPPING, profile)
            cpu.write(controller("random_bytes"), "I", RANDOM)
            for i in range(6):
                # Both an active track and an unreported release block reuse.
                busy = i < first
                cpu.write(controller(f"tracks[{i}]"), "BBBB", 0, int(busy and i % 2), 0xff,
                          1 if busy and not i % 2 else 255)
