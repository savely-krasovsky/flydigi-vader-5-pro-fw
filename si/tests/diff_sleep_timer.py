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


def compare_interrupts(elf, app):
    from diff_memory import MemoryPair
    from sleep import CLIENT, IRQ_CLIENTS, IRQ_SYSTEM, LowPower

    pair = MemoryPair(elf, app, ((POWER, 360), (CLIENT, 4)), LowPower)
    for device in pair.both:
        device.start_timers()
        device.p33.regs[9] = 0xC5
        device.write(POWER + 8, "I", 14321)
        device.write(POWER + 28, "I", 20)
        device.write(POWER + 40, "I", 600)
        first, ops = 0x18800, 0x18C00
        for i in range(2):
            device.write(first + i * 16 + 8, "2I", i, ops)
            device.call(device.symbols.get("list_add_tail", 0x1E0E274), first + i * 16, POWER)
        device.write(ops + 16, "2I", 0x1DF2000, 0x1DF2002)
        for i in range(2):
            def callback(arg, usec, *_, index=i, board=device):
                board.events.append((index, arg, usec, board.p33.regs[9]))
            device.hook(0x1DF2000 + 2 * i, callback)
    pair.check("LP timer setup")

    def check(name):
        a, b = pair.both
        require(a.p33.accesses == b.p33.accesses and a.p33.regs == b.p33.regs, f"{name}: P33")
        require(a.events == b.events, f"{name}: callback order")
        for device in pair.both:
            device.p33.accesses.clear()
            device.events.clear()

    check("setup")
    for line, flags in itertools.product((IRQ_CLIENTS, IRQ_SYSTEM), (0, 32, 128, 160)):
        for device in pair.both:
            device.p33.regs[0x58 + line - IRQ_CLIENTS] = flags
            device.write(POWER + 44, "B", 1)
            device.interrupt(line)
            expected = [(phase, i, 14321, 0xCC) for phase in range(2) for i in range(2)]
            require(device.events == (expected if line == IRQ_CLIENTS and flags & 32 else []),
                    "Timer IRQ phases")
            require(device.p33.regs[9] == 0xC5, "Lost analog settings")
        pair.check("LP timer IRQ")
        check("IRQ")
    for active, count, wake in itertools.product((0, 2), (0, 65535, 0xFFFFFFFE), (0, 32, 160)):
        for device in pair.both:
            device.p33.regs.update({0x35: active, 0x58: wake})
            device.p33.regs.update(enumerate((65536).to_bytes(4, "big"), 0x44))
            device.p33.counters[2] = count
            device.status = iter((0, 0x80))
        pair.call("sleep_timer_rearm", 0x1E0E0A6, budget=20000)
        check("rearm")
    return pair.results()
