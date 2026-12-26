"""Exercise both low-power counters over the P33 SPI port."""

import itertools
import random

from diff_p33 import PowerPair
from machine import require
from sleep import POWER


def compare(elf, app):
    rng = random.Random(0x1E0DAC2)
    pair = PowerPair(elf, app)
    for device in pair.both:
        device.p33.control = 0xC0
    for state, index in itertools.product(range(8), range(2)):
        for device in pair.both:
            device.p33.regs[0x35] = state
        pair.call("sleep_timer_active", 0x1E0D9F2, index, result=True)
    for rate, usec in itertools.product((32000, 32768, 2000000),
                                       (0, 1, 31, 999, 1000, 10**6, 0xFFFFFFFE, 0xFFFFFFFF)):
        for device in pair.both:
            device.write(POWER + 328, "I", rate)
        pair.call("sleep_timer_usec", 0x1E0DB6E, usec, result=True)
        low = pair.call("sleep_timer_cycles", 0x1E0E068, usec, result=True)
        for device in pair.both:
            value = (device.cpu.r[1] << 32) | low
            require(value == (rate * usec + 999999) // 1000000, "Rounded timer interval")
    for i in range(64):
        rate = rng.choice((32768, 32000, 16000, 32000000))
        usec = rng.choice((0, 1000, 0xFFFFFFFE, rng.getrandbits(32)))
        exponent = rng.randbytes(3)
        delays = bytes(v & 7 for v in exponent)
        count = rng.getrandbits(32)
        for device in pair.both:
            device.p33.counters[2] = count
            device.p33.counters[4] = ~count & 0xFFFFFFFF
            device.p33.latency = i % 3
            device.write(POWER + 28, "3I", 6, 1, 129)
            device.write(POWER + 328, "I", rate)
            device.store(POWER + 348, delays)
        base = 0x40 if i % 2 else 0x48
        pair.call("sleep_timer_set", 0x1E0DAC2, base, usec, result=True)
        pair.call("sleep_timer_period", 0x1E0DB88, base + 4, result=True)
        pair.call("sleep_timer_elapsed", 0x1E0DFD0, 2 if i % 2 else 4, result=True)
        pair.call("sleep_timer_remaining", 0x1E0DA0C, result=True)
    return pair.results()
