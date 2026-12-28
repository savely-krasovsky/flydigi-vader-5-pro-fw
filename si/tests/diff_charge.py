"""Compare charger register shadows, timed filters, device events and reports."""

import itertools

from board import CONTROLLER
from charging import Charging, DETECT, FULL_TIMER, INPUT_POWER, INPUT_TIMER, LDO5V, LVCMP, SOURCE
from diff_memory import MemoryPair
from machine import require
from timers import TIMER_RAM
from wakeup import PIN_TABLE, bind_charger_wake


class ChargePair(MemoryPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, (*TIMER_RAM, (0x2934, 2), (CONTROLLER, 1000)), Charging)
        bind_charger_wake(self)
        for device in self.both:
            device.prepare()

    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.p33.regs == b.p33.regs, f"{name}: P33")
        require(a.p33.accesses == b.p33.accesses, f"{name}: SPI")
        require(a.events == b.events, f"{name}: device events")
        for device in self.both:
            device.p33.accesses.clear()

    def poll(self, name):
        for device in self.both:
            device.poll()
        self.check(name)


def compare(elf, app):
    pair = ChargePair(elf, app)
    for addr, shift in itertools.product(range(23, 30), range(8)):
        pair.call("charger_update", 0x1E0B1A0, addr, shift, 8 - shift, 0xED)
    # Seed the shadow and the hardware with complementary values.
    # Untouched bits must come from the shadow even on a narrow update.
    for addr, shadow in ((24, CONTROLLER+69), (26, 0x2934), (27, CONTROLLER+67), (28, CONTROLLER+68)):
        for shift in range(8):
            for width in range(1, 9-shift):
                for cpu in pair.both:
                    cpu.write(shadow, "B", 0xA5)
                    cpu.p33.regs[addr] = 0x5A
                pair.call("charger_update", 0x1E0B1A0, addr, shift, width, 0xD3)
                mask = ((1 << width) - 1) << shift
                expected = (0xA5 & ~mask) | ((0xD3 << shift) & mask)
                require(pair.factory.read(shadow, "B") == (expected,), "Charger register shadow")
                require(pair.factory.p33.regs[addr] == expected, "Charger register transfer")
    for off_filter in (0, 3):
        for device in pair.both:
            device.prepare(off_filter)
        for comparator, supply in ((1, 1), (1, 0), (0, 1), (0, 0), (1, 1), (0, 0)):
            for device in pair.both:
                device.p33.regs.update({LDO5V: supply * DETECT, LVCMP: comparator * DETECT})
            pair.call("charger_input_wake", 0x1E0B24C)
            pair.call("charger_input_wake", 0x1E0B24C)
            polls = 51 if comparator or supply else 11 + off_filter
            for _ in range(polls):
                pair.poll("input filter")
            require(pair.factory.read(INPUT_POWER, "B") == (comparator,), "Input power")
            pair.poll("input timer cleanup")
            for flags, state in itertools.product((0, 128), (0, 1)):
                left, right = (device.link(flags, state) for device in pair.both)
                require(left == right, "Main link")
                require(left == (1 if comparator and not state else 2 if flags else 0),
                        "Unexpected link precedence")
                pair.check("comparator to Main")
    for source, voltage in ((0, 1), (1, 0), (1, 1)):
        for device in pair.both:
            device.p33.regs.update({SOURCE: source * 64, LVCMP: voltage * DETECT})
        pair.call("charger_full_wake", 0x1E0B26A)
        pair.call("charger_full_wake", 0x1E0B26A)
        for _ in range(27):
            pair.poll("full filter")
    compare_cancellation(pair)
    return pair.results()


def compare_cancellation(pair):
    # The timer service receives a 16-bit ID. The wake ISR can still see
    # the previous 32-bit handle until cancellation returns.
    def observe(device):
        def cancel(timer, *_):
            device.events.append((timer, device.read(INPUT_TIMER, "2I"),
                                  device.read(CONTROLLER + 162, "4H")))

        device.hook(device.symbols.get("timer_high_cancel", 0x1E2A716), cancel)

    for device in pair.both:
        observe(device)
        device.prepare(3)

    # Preload the last stable state to avoid posting a duplicate event.
    for voltage, supply, state in ((1, 1, 1), (1, 0, 1), (0, 0, 2), (0, 1, 4)):
        for handle in (0xFFFF0001, 0xABCD0000, 0x1234FFFF):
            for device in pair.both:
                device.events.clear()
                device.write(CONTROLLER + 70, "B", state)
                device.write(CONTROLLER + 162, "4H", 13, 50, 50, 9)
                device.write(INPUT_TIMER, "2I", handle, 0)
                device.p33.regs.update({LVCMP: voltage * DETECT, LDO5V: supply * DETECT})
            pair.call("charger_sample_input", 0x1E0C33E, 0)
            require(pair.factory.events == [(handle & 0xFFFF, (handle, 0), (0, 0, 0, 9))],
                    "Input debounce state at cancellation")
            require(pair.factory.read(INPUT_TIMER, "I") == (0,), "Input handle released")

    for source, retry in ((1, 0), (0, 1)):
        for device in pair.both:
            device.events.clear()
            device.write(CONTROLLER + 168, "H", 25)
            device.write(CONTROLLER + 368, "B", retry)
            device.write(FULL_TIMER, "I", 0xABCD0042)
            device.p33.regs.update({SOURCE: source * 64, LVCMP: DETECT})
        pair.call("charger_sample_full", 0x1E0C52A, 0, budget=20000)
        require(pair.factory.events[0] == (0x42, (0, 0xABCD0042), (0, 0, 0, 0)),
                "Full debounce state at cancellation")
        require(pair.factory.read(FULL_TIMER, "I") == (0,), "Full handle released")


def compare_start(elf, app):
    import random

    from charger_start import BOARD_CHARGER, ONLINE, ChargerStart
    from context import RATE
    from kernel import LOCK_DEPTH

    pair = MemoryPair(elf, app, (*TIMER_RAM, (BOARD_CHARGER, 16), (0x2934, 2),
                                 (CONTROLLER, 412),
                                 (CONTROLLER + 756, 16), (PIN_TABLE, 44)), ChargerStart)
    bind_charger_wake(pair)
    rng = random.Random(0x1E0C5F0)
    for i, (trim, target) in enumerate(itertools.product(range(16), (0, 4, 8, 10, 15, 255))):
        samples = [rng.randrange(1, 4) for _ in range((0, 5, 6, 7, 20)[i % 5])]
        online = len(samples) >= 6
        samples += [0] * (20 - len(samples))
        rng.shuffle(samples)
        rate = (24000000, 32768, 12500000, 96000000)[i % 4]
        next_rate = 48000000 if i % 3 == 0 else rate
        settings = (1, 0, target, rng.randrange(8), rng.randrange(16), i % 2, 100)
        for device in pair.both:
            device.write(RATE + 8, "I", rate)
            device.write(BOARD_CHARGER, "6BH", *settings)
            device.prepare(samples, trim | 0xAD00, next_rate)
        pair.call("charger_start", 0x1E0C5F0, 0, BOARD_CHARGER, result=True, budget=30000)
        a, b = pair.both
        require(a.io == b.io and a.p33.regs == b.p33.regs, f"Charger startup {i}")
        for device in pair.both:
            # Each sample tests sys, lsb, uart and timer in order. The ROM
            # sees the same timer string as both operands on the fourth call.
            names = device.symbols.get("catalog", 0x1E14570) + 8
            query = [(names + 240, names + offset) for offset in (80, 68, 168, 240)]
            require(device.clocks == query * 20, "Comparator clock lookup order")
            expected = [hz // 1000000 * 1000 for hz in (rate, next_rate) for _ in range(10)]
            require(device.periods == expected, "Comparator sample clock")
            require(device.read(ONLINE, "BB") == (int(online), 1), "Detection threshold")
            require(device.read(PIN_TABLE + 7 * 4, "4B") == (0, 0, 0, 63), "Charger input on AUX0")
            require(device.p33.regs[0xC7] & 63 == 58 and not device.p33.regs[0x90] & 128,
                    "Route and mask the charger wake channel")
            device.io.clear()
            device.p33.accesses.clear()

    # A missing board descriptor clears the saved pointer and enters the
    # same interrupt-masked wait as a failed bus assertion. No charger
    # control register should be touched before the descriptor is valid.
    for device, entry in ((pair.factory, 0x1E0C5F0), (pair.rebuilt, "charger_start")):
        device.write(LOCK_DEPTH, "I", 0)
        device.cpu.set_reg("icfg", 0x300)
        try:
            device.call(entry, 0, 0, budget=128)
        except AssertionError as error:
            if not str(error).startswith("Execution budget exhausted"):
                raise
        else:
            raise AssertionError("Charger started without a descriptor")
        wait = device.cpu.pc
        require(device.run(1) == 1 and device.cpu.pc == wait, "Charger assertion wait")
        require(device.read(LOCK_DEPTH, "I") == (1,) and not device.cpu.get_reg("icfg") & 0x200,
                "Interrupt mask during charger assertion")
        require(device.read(ONLINE - 4, "I") == (0,), "Clear missing charger descriptor")
        require(not device.io and not device.p33.accesses, "Charger I/O without a descriptor")
    pair.check("Missing charger descriptor")
    return pair.results()
