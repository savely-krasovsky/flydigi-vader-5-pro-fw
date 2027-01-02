"""Compare the P33 wire protocol, including the shared RTC select bit."""

import itertools

from addresses import at
from kernel import LOCK_DEPTH
from machine import require
from memory import Memory
from test_diff_kernel import KernelPair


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


def test_p33(elf, app):
    pair = PowerPair(elf, app)
    for depth, latency, addr in itertools.product((0, 2), (0, 3),
                                                  (0, 0xAF, 0x100, 0x2CD, 0x3FF, 0x8098, 0x83FF)):
        for device in pair.both:
            device.write(LOCK_DEPTH, "I", depth)
            device.cpu.set_reg("icfg", 0x100 if depth else 0x300)
            device.p33.latency = latency
            device.p33.control = 0x1C0
        pair.call("p33_tx_1byte", addr, 0x55)
        pair.call("p33_or_1byte", addr, 0x38)
        pair.call("p33_and_1byte", addr, 0xFA)
        pair.call("p33_rx_1byte", addr, result=True)
        for width in range(1, 9):
            for shift in range(9 - width):
                pair.call("P33_CON_SET", addr, shift, width, 0xB3)
        pair.call("p33_soft_reset")
        pair.call("power_reset")
        pair.call("wdt_clear")
    for level in range(256):
        pair.call("standby_voltage", level)
        require(pair.factory.p33.regs[0x75] == (0x17 | ((level & 7) << 5)), "WLDO06 level")
    for enabled in (1, 0):
        pair.call("standby_override", enabled)
    for scale, usec in itertools.product((0, 1, 4, 11, 255), (0, 1, 10, 1000)):
        for cpu in pair.both:
            cpu.write(at("power", "delay_scale"), "B", scale)
        before = [device.cpu.steps for device in pair.both]
        pair.call("standby_delay", usec, budget=scale*usec*4 + 30)
        steps = [device.cpu.steps - start for device, start in zip(pair.both, before)]
        require(steps[0] == steps[1], f"Delay loop {scale} x {usec}")
    return pair.results()


def test_regulator(elf, app):
    # Observe the DCDC reset request on the wire. As for p33_soft_reset above,
    # let the CPU finish the register sequence in the model.
    pair = PowerPair(elf, app)
    pmu = 0x1E3E00
    pair.windows += ((at("power", "mode"), 1),)
    for before, mode in itertools.product(range(4), repeat=2):
        for cpu in pair.both:
            cpu.write(at("power", "mode"), "B", before)
            cpu.write(at("power", "delay_scale"), "B", 1)
            cpu.regs[pmu] = 0x1200
            cpu.p33.control = 0xC0
            cpu.p33.regs.update({0: 0x88, 1: 0x82, 7: 0xC0, 0xA0: 0})
        pair.call("br23_set_regulator_mode", mode, budget=10000)
        for cpu in pair.both:
            require(cpu.read(at("power", "mode"), "B") == (mode,), "Selected regulator")
            dcdc = before != mode and mode == 3
            require(cpu.regs[pmu] == (0x9600 if dcdc else 0x1200), "Clock retention")
            require(cpu.p33.regs[0xA0] == (16 if dcdc else 0), "DCDC reset request")
            if before == mode or mode < 2:
                require(not cpu.events, "Unchanged or passive mode touched P33")
            elif dcdc:
                require(cpu.p33.regs[7] == 0xE6, "DCDC trims")
            else:
                require(cpu.p33.regs[0] == 0x84, "Select LDO")
    return pair.results()
