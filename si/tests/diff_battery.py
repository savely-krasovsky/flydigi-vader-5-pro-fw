"""Run the original battery block through its call to the motion sampler."""

from itertools import product
from random import Random

from board import CONTROLLER
from diff_boot import BOOT
from diff_kernel import KernelPair
from machine import Machine, RETURN, require

CHANNELS = CONTROLLER+1820
TOTAL = CONTROLLER+292
REFERENCE, DIVIDER = 15, 0x50000f


class Battery(Machine):
    def tick(self):
        if not self.tracing:
            self.call("battery_tick")
            return
        c = self.cpu
        c.set_reg("sp", self.call_stack-44)
        c.set_reg("rets", RETURN)
        c.set_reg(9, 0)
        c.set_reg(13, CONTROLLER)
        c.pc = 0x1E0A7F0
        self.terminated = False
        stop = 0x1E0A934
        c.add_breakpoint(stop)
        require(self.resume(c.pc, 5000, (stop,)) == stop, "Motion sampler")


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 1900),), Battery)
    rng = Random(0x1E0A7F0)
    for cpu in pair.both:
        cpu.store(CONTROLLER, bytes(1900))
        cpu.store(CHANNELS, b"\xff"*64)
        cpu.write(CHANNELS+8, "IH", REFERENCE, 1168)
        cpu.write(CHANNELS+48, "IH", DIVIDER, 875)
    for channel in (REFERENCE, DIVIDER, 0, 0xffffffff):
        pair.call("adc_sum", 0x1E0497A, channel, result=True)

    def tick():
        for cpu in pair.both:
            cpu.tick()
        pair.check("battery_tick")

    edges = (3450, 3500, 3600, 3700, 3800, 3900, 4000, 4100)
    for level, edge, offset in product((0, 1, 2, 3, 4, 5, 160), edges, (-1, 0, 1)):
        mv = edge + offset
        for cpu in pair.both:
            cpu.write(BOOT+30, "H", 0)
            cpu.write(CONTROLLER+21, "BBB", 63, level, 0xff)
            cpu.write(TOTAL, "I", mv * 64 - 3500)
        tick()
        require(pair.factory.read(TOTAL, "I") == (0,), "Completed voltage window")
    for trim, reference in product(range(64), (0, 1, 4100, 65535)):
        state = rng.randbytes(320)
        reading = rng.getrandbits(16)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(BOOT+30, "H", trim << 4)
            cpu.write(CHANNELS+12, "H", reference)
            cpu.write(CHANNELS+52, "H", reading)
        tick()
    return pair.results()
