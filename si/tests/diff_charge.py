"""Compare charger register shadows, timed filters, device events and reports."""

import itertools

from board import CONTROLLER
from charging import Charging, DETECT, INPUT_POWER, LDO5V, LVCMP, SOURCE
from diff_memory import MemoryPair
from machine import require
from timers import TIMER_RAM


class ChargePair(MemoryPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, (*TIMER_RAM, (0x2934, 2), (CONTROLLER, 1000)), Charging)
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
    return pair.results()
