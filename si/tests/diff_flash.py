"""Compare SFC clock updates and GPIO retention for all flash routes."""

import random

from diff_memory import MemoryPair
from flash import Flash, PINS, PORT_D, ROUTE, SFC
from machine import require


def compare(elf, app):
    pair = MemoryPair(elf, app, ((PINS, 7),), Flash)
    rng = random.Random(0x1F0200)
    for rate in (0, 1, 3, 25, 127, 255):
        for device in pair.both:
            device.regs[SFC] = 0x7123
            device.cache_delay = 4
            device.busy_delay = 5
        pair.call("sfc_set_rate", 0x1A2, rate)
        require(pair.factory.io == pair.rebuilt.io, "Clock update order")
    for route in range(4):
        for _ in range(8):
            pins = [rng.getrandbits(32) for _ in range(7)]
            for device in pair.both:
                device.regs[SFC] = 1
                device.regs[ROUTE] = route << 16
                device.regs.update(zip(range(PORT_D, PORT_D + 28, 4), pins))
                device.io.clear()
            pair.call("sfc_suspend", 0x1F8)
            require(pair.factory.io == pair.rebuilt.io, "Pin save order")
            require(not pair.rebuilt.regs[SFC] & 1, "Flash still enabled")
    return pair.results()
