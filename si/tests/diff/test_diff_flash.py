"""Compare SFC clock updates and GPIO retention for all flash routes."""

import itertools
import random

from addresses import at, size
from board import controller
from flash import CHARGER, DIVIDER, PINS, PLED, PORT_D, ROUTE, SFC, Flash, Standby
from machine import require
from sleep import PMU_CONTROL, POWER
from test_diff_memory import MemoryPair


def test_flash(elf, app):
    pair = MemoryPair(elf, app, ((PINS, size("FlashPins")),), Flash)
    rng = random.Random(0x1F0200)
    for rate in range(256):
        for device in pair.both:
            device.regs[SFC] = 0x7123
            device.cache_delay = rate % 5
            device.busy_delay = rate % 6
            device.io.clear()
        pair.call("sfc_set_rate", rate)
        require(pair.factory.io == pair.rebuilt.io, "Clock update order")
        require(pair.factory.regs[SFC+4] == rate and pair.factory.regs[SFC] == 0x7123,
                f"Flash divider {rate}")
    for route in range(4):
        for _ in range(8):
            pins = [rng.getrandbits(32) for _ in range(7)]
            for device in pair.both:
                device.regs[SFC] = 1
                device.regs[ROUTE] = route << 16
                device.regs.update(zip(range(PORT_D, PORT_D + 28, 4), pins))
                device.io.clear()
            pair.call("sfc_sleep", stage="sfc_suspend")
            require(pair.factory.io == pair.rebuilt.io, "Pin save order")
            require(not pair.rebuilt.regs[SFC] & 1, "Flash still enabled")
    return pair.results()


def test_standby(elf, app):
    pair = MemoryPair(elf, app, ((PINS, 8), (controller("saved_divider"), 4), (POWER, 360)),
                      Standby)
    oscillator, bias = 0x1E1920, 0x1E1924
    rng = random.Random(0xBEA)
    for i, (mode, source, led, charge, shunt) in enumerate(
            itertools.product((1, 3), (0, 1, 2), (0, 1), (0, 1), (0, 1))):
        registers = {a: rng.randrange(256) for a in range(PORT_D, PORT_D + 28, 4)}
        registers.update({DIVIDER: rng.getrandbits(32), PMU_CONTROL: (i % 4) * 64,
                          ROUTE: (i % 4) << 16, PLED: led, bias: rng.getrandbits(32)})
        analog = {a: rng.randrange(256) for a in range(24)}
        for device in pair.both:
            device.regs.update(registers)
            device.write(CHARGER, "B", charge)
            device.write(at("power", "mode"), "B", mode)
            device.write(at("power", "reset_on_wake"), "B", 0)
            device.write(at("power", "delay_scale"), "B", i % 7)
            device.write(at("power", "source"), "B3xBB", source, shunt, i % 8)
            device.oscillator_delay = 4
            device.p33.regs.update(analog)
            device.p33.regs[0x35] = 1
            device.pmu_delay = 2
        for name in ("regulator_suspend", "standby_enter", "regulator_resume"):
            pair.call(name)
            left, right = pair.both
            require(left.io == right.io, f"{name}: hardware access order, case {i}")
            if name == "regulator_suspend":
                mode_word, low_bits = (0x3211990d, 0x102) if source == 2 else (0x33199ccb, 0x706)
                require(left.regs[oscillator] == mode_word, "Oscillator standby mode")
                require(left.regs[bias] == (registers[bias] & ~0x7fff) | low_bits,
                        "Preserve upper analog settings")
            require(left.p33.regs == right.p33.regs, f"{name}: analog settings")
            for device in pair.both:
                device.io.clear()
                device.p33.accesses.clear()
    return pair.results()
