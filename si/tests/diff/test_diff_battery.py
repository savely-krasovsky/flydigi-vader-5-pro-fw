"""Run the original battery block through its call to the motion sampler."""

from itertools import product
from random import Random

from addresses import at
from board import CONTROLLER, controller
from machine import Machine, RETURN, require
from test_diff_kernel import KernelPair
from test_diff_user_task import TICK

CHANNELS = controller("adc_scan")
TOTAL = controller("battery_sum")
REFERENCE, DIVIDER = 15, 0x50000f


class Battery(Machine):
    # The eFuse trim shares a word with the bootloader chip ID.
    windows = ((CONTROLLER, 1900), (at("boot_info", "chip_id"), 4))

    def prepare(self):
        self.pending_window = None
        self.task = self.symbols["user_task"]
        self.motion = self.symbols["motion_push"]
        wait = self.symbols["task_wait"]
        self.stops = (wait, wait + 0x2000000)
        for pc in (*self.stops, self.motion):
            self.cpu.add_breakpoint(pc)
        self.hook(self.symbols["os_time_dly"], lambda *_: None)

    def run(self, count):
        if self.pending_window is None:
            return super().run(count)
        steps = super().run(1)
        complete = self.read(controller("battery_samples"), "B") == (64,)
        if complete and self.pending_window in self.cpu.r:
            # The completed average is now available and the previous
            # level sampled. Simulate a concurrent initialization write.
            self.write(controller("battery_level"), "B", 160)
            self.pending_window = None
        return steps

    def tick(self):
        # Run both implementations from the task entry. Stop before motion
        # sampling so only the battery window has touched the report.
        self.write(controller("input_paused_for_update"), "B", 0)
        self.write(controller("stopping"), "B", 0)
        c = self.cpu
        c.set_reg("sp", self.call_stack)
        c.set_reg("rets", RETURN)
        c.pc = self.task
        self.terminated = False
        require(self.resume(c.pc, 1000, self.stops) in self.stops, "User inbox")
        self.write(c.r[0], "I", TICK)
        c.set_reg(0, 13)
        c.pc = c.get_reg("rets")
        require(self.resume(c.pc, 5000, (self.motion,)) == self.motion, "Motion sampler")


def test_battery(elf, app):
    pair = KernelPair(elf, app, Battery.windows, Battery)
    rng = Random(0x1E0A7F0)
    for cpu in pair.both:
        cpu.prepare()
        cpu.store(CONTROLLER, bytes(1900))
        cpu.store(CHANNELS, b"\xff"*64)
        cpu.write(controller("adc_scan.slots[1]"), "IH", REFERENCE, 1168)
        cpu.write(controller("adc_scan.slots[6]"), "IH", DIVIDER, 875)
    for channel in (REFERENCE, DIVIDER, 0, 0xffffffff):
        pair.call("adc_get_value", channel, result=True)

    def tick():
        for cpu in pair.both:
            cpu.tick()
        pair.check("battery_tick")

    # Between complete windows the stored level is forwarded unchanged.
    # Invalid values saturate only in the report.
    for level in range(256):
        for cpu in pair.both:
            cpu.write(controller("battery_samples"), "2B", 0, level)
            cpu.write(controller("battery_code"), "B", 0xA5)
        tick()
        require(pair.factory.read(controller("battery_level"), "B") == (level,),
                "Stored battery level")
        require(pair.factory.read(controller("battery_code"), "B") == (min(level, 4) << 5,),
                f"Battery report code for {level}")

    edges = (3450, 3500, 3600, 3700, 3800, 3900, 4000, 4100)
    for level, edge, offset in product((0, 1, 2, 3, 4, 5, 160), edges, (-1, 0, 1)):
        mv = edge + offset
        for cpu in pair.both:
            cpu.write(at("boot_info", "trim"), "H", 0)
            cpu.write(controller("battery_samples"), "BBB", 63, level, 0xff)
            cpu.write(TOTAL, "I", mv * 64 - 3500)
        tick()
        require(pair.factory.read(TOTAL, "I") == (0,), "Completed voltage window")
    for mv in (3241, 3449, 3450, 3601):
        for cpu in pair.both:
            cpu.pending_window = mv
            cpu.write(controller("battery_samples"), "BBB", 63, 0, 12)
            cpu.write(TOTAL, "I", mv * 64 - 3500)
        tick()
        require(all(cpu.pending_window is None for cpu in pair.both), "Completed average sampled")
        expected = mv > 3600, 13 if mv < 3450 else 0
        require(pair.factory.read(controller("battery_level"), "BB") == expected,
                "Battery level published even for a consecutive low window")

    for trim, reference in product(range(64), (0, 1, 4100, 65535)):
        state = rng.randbytes(320)
        reading = rng.getrandbits(16)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(at("boot_info", "trim"), "H", trim << 4)
            cpu.write(controller("adc_scan.slots[1].sum"), "H", reference)
            cpu.write(controller("adc_scan.slots[6].sum"), "H", reading)
        tick()

    # Divide before multiplying by four. Only trim bits 4..9 set the bandgap.
    for trim, reference, reading, mv in ((0, 3, 1, 389), (0xffff, 3, 1, 356),
                                         (0xfdff, 1, 65535, 1267 * 65535)):
        for cpu in pair.both:
            cpu.write(controller("battery_samples"), "B", 0)
            cpu.write(TOTAL, "I", 0)
            cpu.write(at("boot_info", "trim"), "H", trim)
            cpu.write(controller("adc_scan.slots[1].sum"), "H", reference)
            cpu.write(controller("adc_scan.slots[6].sum"), "H", reading)
        tick()
        require(pair.factory.read(TOTAL, "I") == (4 * mv,), "Quarter-scale battery conversion")

    # Before the first complete scan either channel may be absent.
    for has_reference, has_battery in product((False, True), repeat=2):
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(1900))
            cpu.write(at("boot_info", "trim"), "H", 0)
            cpu.store(CHANNELS, b"\xff" * 64)
            if has_reference:
                cpu.write(CHANNELS, "IH", REFERENCE, 1168)
            if has_battery:
                cpu.write(controller("adc_scan.slots[1]"), "IH", DIVIDER, 875)
        tick()
        expected = 3500 if has_reference and has_battery else 0
        require(pair.factory.read(TOTAL, "I") == (expected,), "Partial ADC scan")
    return pair.results()
