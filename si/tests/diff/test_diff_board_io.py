"""Board startup, including the PA14 pulse and all power-switch combinations."""

import itertools
import random

from board import CONTROLLER, PORTS
from board_io import BoardIO, DISPLAY, WAKE_SAMPLES
from machine import require
from test_diff_memory import MemoryPair
from timers import HIGH_TICKS


def test_board_io(elf, app):
    rng = random.Random(0x1E02E20)
    pair = MemoryPair(elf, app, ((CONTROLLER, 2500), (DISPLAY, 4), (WAKE_SAMPLES, 1),
                                 (HIGH_TICKS, 4)), BoardIO)
    for device in pair.both:
        device.prepare_clock()
    for pins, model in itertools.product(range(8), (0, 144, 146)):
        inputs = (pins & 3) << 8 | (pins >> 2) << 15
        port = {reg: rng.getrandbits(8) for reg in range(0x8099, 0x809E)}
        for device in pair.both:
            device.p33.regs.update(port)
            device.model_record = bytes(16) + bytes([model]) + bytes(15)
            device.start_board(inputs)
        a, b = pair.both
        require(a.io == b.io and a.p33.accesses == b.p33.accesses, "GPIO initialization order")
        require(a.events == b.events, "Model and LED startup")
        pair.check("board_io_start")
    for samples, high in itertools.product((0, 1, 16, 17, 18, 254, 255), (0, 1)):
        for device in pair.both:
            device.write(WAKE_SAMPLES, "B", samples)
            device.pins[0] = high << 15
            device.io.clear()
        held = pair.call("board_wake_held", result=True)
        for device in pair.both:
            require(device.io == [("pin", PORTS[0], high << 15)], "Read PA15 once per tick")
        # The eighteenth low sample fires and restarts the hold interval.
        # The threshold check precedes the wrapping byte increment.
        require(held == (not high and samples >= 17), "Active-low wake threshold")
        expected = 0 if high or held else samples + 1
        require(pair.factory.read(WAKE_SAMPLES, "B") == (expected,), "Wake counter")
    return pair.results()
