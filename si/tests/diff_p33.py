"""Compare the P33 wire protocol, including the shared RTC select bit."""

import itertools

from diff_kernel import KernelPair
from kernel import LOCK_DEPTH
from machine import require
from memory import Memory


class Power(Memory):
    def p33_access(self, op, address, value):
        self.events.append((op, address, value))


class PowerPair(KernelPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, (), Power)

    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.events == b.events, f"{name}: SPI transaction")
        require(a.p33.accesses == b.p33.accesses, f"{name}: write order")
        require(a.p33.regs == b.p33.regs, f"{name}: P33 state")
        for machine in self.both:
            require(machine.p33.control == 0xC0, f"{name}: chip select or bus configuration")
            machine.p33.accesses.clear()


def compare(elf, app):
    pair = PowerPair(elf, app)
    for depth, latency, addr in itertools.product((0, 2), (0, 3),
                                                  (0, 0xAF, 0x100, 0x2CD, 0x3FF, 0x8098, 0x83FF)):
        for device in pair.both:
            device.write(LOCK_DEPTH, "I", depth)
            device.cpu.set_reg("icfg", 0x100 if depth else 0x300)
            device.p33.latency = latency
            device.p33.control = 0x1C0
        pair.call("p33_write", 0x128, addr, 0x55)
        pair.call("p33_or", 0x9C, addr, 0x38)
        pair.call("p33_and", 0x58, addr, 0xFA)
        pair.call("p33_read", 0xE0, addr, result=True)
        for width in range(1, 9):
            for shift in range(9 - width):
                pair.call("p33_update", 0x170, addr, shift, width, 0xB3)
        pair.call("p33_reset", 0x198)
        pair.call("power_reset", 0x1E0AE3A)
    return pair.results()
