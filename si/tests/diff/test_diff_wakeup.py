"""Differential GPIO setup, peripheral wake sources and RTC status handling."""

import itertools
import random
from collections import Counter

from addresses import at, size
from board import CONTROLLER
from charging import FULL_TIMER, INPUT_TIMER
from machine import OK, RETURN, require
from p33 import READ, WRITE
from test_diff_memory import MemoryPair
from timers import TIMER_RAM
from usb import IO as USB_IO
from wakeup import CHARGER_WAKE, IRQ, PIN_TABLE, RTC, Wakeup, bind_charger_wake


# Scratch for one pin description and for the table of eight pointers to them.
PIN, PINS = 0x7100, 0x7080
MASK = at("wake_mask")


class WakePair(MemoryPair):
    def __init__(self, elf, app, model=Wakeup, *, swapped=False):
        super().__init__(elf, app, (*TIMER_RAM, (CONTROLLER, 780), (PIN_TABLE, 44),
                                    (at("active_wake"), 4)), model)
        bind_charger_wake(self, swapped=swapped)

    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.p33.regs == b.p33.regs, f"{name}: P33 state")
        require(a.io == b.io, f"{name}: MMIO transaction order")
        for device in self.both:
            device.p33.accesses.clear()
            device.io.clear()


def test_charger(elf, app):
    # Swap the charger addresses. The BR23 binary checks for a nonzero
    # registration but calls the handler belonging to the wake source.
    counts, visited = Counter(), set()
    for source, inputs, full in itertools.product((8, 64, 72), (False, True), (False, True)):
        pair = WakePair(elf, app, swapped=True)
        for cpu in pair.both:
            cpu.configure()
            on_input, on_full = cpu.read(CHARGER_WAKE, "2I")
            cpu.write(CHARGER_WAKE, "2I", on_full if inputs else 0, on_input if full else 0)
            cpu.p33.regs.update({0xA8: source, 0xA9: 7})
        pair.call("collect_sources", result=True)
        for addr, expected in ((INPUT_TIMER, source & 8 and inputs),
                               (FULL_TIMER, source & 64 and full)):
            require(bool(pair.factory.read(addr, "I")[0]) == bool(expected),
                    "Charger wake dispatch")
        calls, reached = pair.results()
        counts.update(calls)
        visited.update(reached)
    return counts, visited


class PinObserver(Wakeup):
    """Replace the caller's pin description after each visible byte."""

    ordered_windows = ((at("charger_control"), 4), (PINS, 32), (PIN, 32),
                       (PIN_TABLE, size("wake_pins")))
    pending = None
    defer_reset = False

    def p33_access(self, op, address, value):
        if self.defer_reset and op == WRITE and address == 0xA0 and value & 16:
            self.events.append(("reset", value))
            return
        super().p33_access(op, address, value)

    def run(self, count):
        if self.pending is None:
            return super().run(count)
        steps = super().run(1)
        if self.load(self.pending, 1) != b"\xa5":
            self.store(PIN, self.replacement)
            self.pending = None
        return steps


def profile_masks(pair):
    """One source per channel, with a mix of GPIO and dedicated wake pads."""
    ports, records = PINS, PIN
    pins = (15, 27, 39, 52, 61, 62, 63, 64)
    lines = (15, 27, 39, 52, 56, 57, 58, 59)
    # Pre-bias both USB pads against their requested edges. Keep an
    # unrelated mode bit set to catch a write to the entire register.
    initial_usb = (1 << 11) | (1 << 6) | (1 << 5)
    for mask in (0, 0x0F, 0xF0, 0x55, 0xAA, 0xFF):
        for cpu in pair.both:
            cpu.write(ports, "8I", *(records + 4 * i for i in range(8)))
            cpu.write(MASK, "B", mask)
            cpu.store(PIN_TABLE, bytes(size("wake_pins")))
            cpu.p33.regs.update({0x90: 0, 0x91: 0x55, 0x92: 0, 0x95: 0, 0xAA: 0x78})
            cpu.regs[RTC] = 0x40
            cpu.regs[USB_IO] = initial_usb
            for i, pin in enumerate(pins):
                cpu.write(records + 4 * i, "4B", 1, i % 2, 2, pin)
                cpu.p33.regs[0xC0 + i] = 0xC0
                if i < 4:
                    port = 0x1E5000 + i * 64
                    for offset in (8, 16, 20, 32):
                        cpu.regs[port + offset] = 1
        pair.call("wake_pins_configure", ports, budget=25000)
        for cpu in pair.both:
            p33 = cpu.p33.regs
            require(cpu.regs[RTC] == 0x50, "RTC control after wake setup")
            require(p33[0x90] == p33[0x92] == mask, "Clear and arm selected wake pins")
            require(p33[0x91] == mask ^ 0x55, "Preserve disabled wake edges")
            require(p33[0x95] == mask & 15, "Only GPIO uses the wake filter")
            require(p33[0xAA] == (0x7F if mask & 15 else 0x78), "GPIO filter width")
            usb = initial_usb
            if mask & (1 << 4):  # D+ rising
                usb &= ~(1 << 6)
                usb |= (1 << 13) | (1 << 2) | (1 << 4)
            if mask & (1 << 5):  # D- falling
                usb &= ~(1 << 5)
                usb |= (1 << 14) | (1 << 3) | (1 << 7)
            require(cpu.regs[USB_IO] == usb, "Wake pad bias and input enables")
            for i, line in enumerate(lines):
                enabled = mask & (1 << i)
                saved = cpu.load(records + 4 * i, 4) if enabled else bytes(4)
                require(cpu.load(PIN_TABLE + 4 * i, 4) == saved, "Wake table channel mask")
                require(p33[0xC0 + i] == 0xC0 | (line if enabled else 0), "Wake pad selector")
                if i < 4:
                    port = 0x1E5000 + i * 64
                    bit = 1 << (line & 15) if enabled else 0
                    require(cpu.regs[port + 8] == cpu.regs[port + 32] == 1 | bit, "GPIO input")
                    require(cpu.regs[port + 16] == 1 | (bit if i % 2 else 0), "Wake pull-up")
                    require(cpu.regs[port + 20] == 1 | (0 if i % 2 else bit), "Wake pull-down")


def deferred_pad_reset(pair):
    """Model a delayed P33 reset on unsupported pads in the USB group."""
    for cpu in pair.both:
        cpu.defer_reset = True
        cpu.observe_call("route_wake",
                         lambda channel, port, line, _, cpu=cpu:
                         cpu.events.append(("route", channel, port, line)))
    for pin, r4 in itertools.product((56, 60, 65, 255),
                                     (0, 1, 0x80, 0x7F, 0xFFFFFFFF, 0x12345678)):
        for cpu in pair.both:
            cpu.cpu.set_reg(4, r4)
            cpu.write(PIN, "4B", 1, 1, 2, pin)
            cpu.p33.regs.update({0xC2: 0x80, 0xA0: 4, 0x90: 0, 0x92: 0})
        pair.call("wake_pin_configure", 2, PIN)
        for cpu in pair.both:
            require(cpu.events == [("reset", 0x14), ("route", 2, 61, r4 & 255)],
                    "Route the caller's low R4 byte after requesting reset")
            require(cpu.cpu.get_reg(4) == r4, "Preserve R4 across pad fault")
            require(cpu.read(at("wake_pins", "[2]"), "4B") == (1, 1, 2, pin),
                    "Save unsupported pad")
            regs = cpu.p33.regs
            require(regs[0x90] == regs[0x92] == 4, "Clear and arm channel after pad fault")
            require(regs[0xC2] == 0xB0 | (r4 & 15), "Retain upper selector bits and bank D")


def test_routing(elf, app):
    pair = WakePair(elf, app, PinObserver)
    for cpu in pair.both:
        cpu.configure()
    profile_masks(pair)
    # A channel outside 0..7 falls back to register zero. Exercise the
    # mapping helper directly so no invalid table index reaches C.
    for channel, port in itertools.product((*range(8), 8, 255),
                                           (0, 16, 32, 48, 61, 62, 63, 64, 255)):
        reg = 0xC0 + channel if channel < 8 else 0
        bank = {16: 16, 32: 32, 48: 48, 61: 48, 63: 48}.get(port, 0)
        for cpu in pair.both:
            cpu.p33.regs[reg] = 0xC0
        pair.call("route_wake", channel, port, 5)
        require(pair.factory.p33.regs[reg] == 0xC0 | bank | 5, "Wake pad selection")

    # Channels 0 and 7 route the saved pin number. USB and auxiliary pads use
    # the saved edge too. GPIO rereads both pull and edge after the copy.
    # Bank D shares its upper selectors with USB D+/D- and the two
    # auxiliary inputs. Only GPIO channels enable the P33 glitch filter.
    for channel, number, falling in itertools.product((0, 7), (52, 61, 62, 63, 64), (0, 1)):
        selector = 0xC0 + channel
        for cpu in pair.both:
            cpu.p33.regs.update({selector: 0xC0, 0x95: 0x24, 0x91: 0x55})
            cpu.write(PIN, "4B", 1, falling, 2, number)
        pair.call("wake_pin_configure", channel, PIN)
        registers = pair.factory.p33.regs
        mask = 1 << channel
        line = 52 if number == 52 else 56 + number - 61
        require(registers[selector] == 0xC0 | line, "Wake port and bank D line")
        require(registers[0x91] == (0x55 & ~mask) | falling << channel, "Wake edge")
        require(registers[0x95] == 0x24 | (mask if number == 52 else 0), "GPIO wake filter")

    slot = at("wake_pins", "[2]")
    for pins, falling, offset in itertools.product(((3, 2), (17, 16), (35, 34), (49, 48),
                                                    (61, 62), (62, 61), (63, 64), (64, 63)),
                                                   (0, 1), range(4)):
        original = bytes((0, falling, 2, pins[0]))
        replacement = bytes((1, 1 - falling, 17, pins[1]))
        saved = original[:offset + 1] + replacement[offset + 1:]
        for cpu in pair.both:
            cpu.store(slot, b"\xa5" * 4)
            cpu.store(PIN, original)
            cpu.pending = slot + offset
            cpu.replacement = replacement
        pair.call("wake_pin_configure", 2, PIN)
        line = saved[3] if saved[3] < 56 else 56 + saved[3] - 61
        edge = replacement[1] if saved[3] < 56 else saved[1]
        for cpu in pair.both:
            require(cpu.pending is None and cpu.load(slot, 4) == saved, "Wake pin copy order")
            require(cpu.p33.regs[0xC2] & 63 == line, "Saved wake pin")
            require(cpu.p33.regs[0x91] & 4 == edge << 2, "Wake edge sample")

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
    deferred_pad_reset(pair)
    return pair.results()


def test_wakeup(elf, app):
    pair = WakePair(elf, app)
    for variant in range(2):
        for device in pair.both:
            device.configure(variant)
        pair.check("board wake profile")
    pins = (*range(16), *range(16, 28), *range(32, 40), *range(48, 53), *range(61, 65))
    for pin, edge, pull in itertools.product(pins, (0, 1), (0, 1)):
        for device in pair.both:
            device.write(PIN, "4B", pull, edge, 2, pin)
            device.write(PINS, "8I", *(PIN if i == pin % 8 else 0 for i in range(8)))
        pair.call("wake_pins_configure", PINS)
    rng = random.Random(0x1E0CB10)
    for source in range(128):
        flags = rng.randrange(256)
        sub = rng.randrange(8)
        for device in pair.both:
            device.p33.regs.update({0xA8: source, 0xA9: sub, 0x93: flags})
        pair.call("wake_sources", result=True)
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
        core.pc = device.symbols["wake_sources"]
        core.set_reg("sp", device.call_stack)
        core.set_reg("rets", RETURN)
        require(device.run(1024) == 1024 and core.status == OK, "Wake diagnostic")
        spin = core.pc
        require(spin != RETURN and core.step() == 1 and core.pc == spin, "Wake halt")
        require(core.get_reg(0) == core.get_reg("ssp"), "Supervisor stack snapshot")
    pair.check("fatal wake source")
    return pair.results()
