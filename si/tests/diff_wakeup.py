"""Differential GPIO setup, peripheral wake sources and RTC status handling."""

import itertools
import random
from collections import Counter

from board import CONTROLLER
from charging import FULL_TIMER, INPUT_TIMER
from diff_memory import MemoryPair
from machine import OK, RETURN, require
from p33 import READ
from timers import TIMER_RAM
from wakeup import IRQ, PIN_TABLE, RTC, Wakeup


class WakePair(MemoryPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, (*TIMER_RAM, (CONTROLLER, 780), (PIN_TABLE, 44), (0x6D90, 4)),
                         Wakeup)

    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.p33.regs == b.p33.regs, f"{name}: P33 state")
        require(a.io == b.io, f"{name}: MMIO transaction order")
        for device in self.both:
            device.p33.accesses.clear()
            device.io.clear()


def compare_charger(elf, app):
    # Swap the charger addresses. The BR23 binary checks for a nonzero
    # registration but calls the handler belonging to the wake source.
    counts, visited = Counter(), set()
    for source, inputs, full in itertools.product((8, 64, 72), (0, 0x1E0B26A), (0, 0x1E0B24C)):
        pair = WakePair(elf, app)
        for cpu in pair.both:
            cpu.configure()
            cpu.write(CONTROLLER+404, "II", inputs, full)
            cpu.p33.regs.update({0xA8: source, 0xA9: 7})
        pair.call("collect_sources", 0x1E0B288, result=True)
        for addr, expected in ((INPUT_TIMER, source & 8 and inputs), (FULL_TIMER, source & 64 and full)):
            require(bool(pair.factory.read(addr, "I")[0]) == bool(expected), "Charger wake dispatch")
        calls, reached = pair.results()
        counts.update(calls)
        visited.update(reached)
    return counts, visited


def compare_routing(elf, app):
    pair = WakePair(elf, app)
    for cpu in pair.both:
        cpu.configure()
    # A channel outside 0..7 falls back to register zero. Exercise the
    # mapping helper directly so no invalid table index reaches C.
    for channel, port in itertools.product((*range(8), 8, 255), (0, 16, 32, 48, 61, 62, 63, 64, 255)):
        reg = 0xC0 + channel if channel < 8 else 0
        bank = {16: 16, 32: 32, 48: 48, 61: 48, 63: 48}.get(port, 0)
        for cpu in pair.both:
            cpu.p33.regs[reg] = 0xC0
        pair.call("route_wake", 0x1E0AEE8, channel, port, 5)
        require(pair.factory.p33.regs[reg] == 0xC0 | bank | 5, "Wake pad selection")

    for cpu in pair.both:
        def change_pin(op, address, value, cpu=cpu, observe=cpu.p33.observe):
            observe(op, address, value)
            if op == READ and address == 0x93:
                cpu.write(0, "B", 1 - cpu.read(0, "B")[0])

        cpu.p33.observe = change_pin
        cpu.regs[RTC] = 0x11
        cpu.p33.regs.update({0xA8: 0, 0x80A8: 8, 0x93: 0x40})
    for pin in (0, 1):
        for cpu in pair.both:
            cpu.write(0, "B", pin)
            cpu.interrupt(IRQ, budget=10000)
            require(cpu.read(0, "B") == (1-pin,), "Pin changed during P33 read")
            require(cpu.p33.regs[0x92] == 0x40 | (1 << pin), "Acknowledge latched selector")
        pair.check("RTC pin sample")
    return pair.results()


def compare(elf, app):
    pair = WakePair(elf, app)
    for variant in range(2):
        for device in pair.both:
            device.configure(variant)
        pair.check("board wake profile")
    pins = (*range(16), *range(16, 28), *range(32, 40), *range(48, 53), *range(61, 65))
    for pin, edge, pull in itertools.product(pins, (0, 1), (0, 1)):
        for device in pair.both:
            device.write(0x7100, "4B", pull, edge, 2, pin)
            device.write(0x7080, "8I", *(0x7100 if i == pin % 8 else 0 for i in range(8)))
        pair.call("wake_pins_configure", 0x1E0B168, 0x7080)
    rng = random.Random(0x1E0CB10)
    for source in range(128):
        flags = rng.randrange(256)
        sub = rng.randrange(8)
        for device in pair.both:
            device.p33.regs.update({0xA8: source, 0xA9: sub, 0x93: flags})
        pair.call("wake_sources", 0x1E0B38C, result=True)
    for source in range(256):
        for device in pair.both:
            device.regs[RTC] = 0x11 | (source & 0xE0)
            device.write(0, "B", source % 3)
            device.p33.regs[0x80A8] = source
            device.p33.regs[0xA8] = source & 0x4A
            device.interrupt(IRQ, budget=10000)
        pair.check("RTC IRQ")
    # Wake source bit seven halts after taking a diagnostic snapshot.
    # Run beyond the register reads and check a self-branch in both images.
    for device in pair.both:
        device.p33.regs[0xA8] = 0x80
        core = device.cpu
        core.pc = device.symbols.get("wake_sources", 0x1E0B38C)
        core.set_reg("sp", device.call_stack)
        core.set_reg("rets", RETURN)
        require(device.run(1024) == 1024 and core.status == OK, "Wake diagnostic")
        spin = core.pc
        require(spin != RETURN and core.step() == 1 and core.pc == spin, "Wake halt")
        require(core.get_reg(0) == core.get_reg("ssp"), "Supervisor stack snapshot")
    pair.check("fatal wake source")
    return pair.results()
