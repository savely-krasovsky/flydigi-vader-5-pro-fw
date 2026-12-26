"""BR23 channel dividers, carrier mode and analog I/Q correction."""

import random

from diff_radio import CONFIG
from diff_storage import StoragePair, WINDOWS
from machine import require
from records import Records
from storage import Storage

MODEM, ANALOG, BASE = 0x1CFC00, 0x1E1900, 0x1CFC88
TRIM = 0xE55C
PLL = CONFIG+56
PORTS = (*range(MODEM, MODEM+44, 4), *range(ANALOG, ANALOG+88, 4), BASE)


class RadioPort(Records, Storage):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys(PORTS, 0))
        self.accesses = []

    def mmio(self, address, width, write, value):
        if address not in PORTS:
            return super().mmio(address, width, write, value)
        require(width == 4, f"Radio port {address:#x}")
        if write:
            self.regs[address] = value
        else:
            value = self.regs[address]
        self.accesses.append((address, write, value))
        return value


class RadioPair(StoragePair):
    def check(self, name):
        before, after = (cpu.accesses for cpu in self.both)
        if before != after:
            i = next((i for i, (a, b) in enumerate(zip(before, after)) if a != b),
                     min(len(before), len(after)))
            raise AssertionError(f"{name} radio access {i}: {before[i:i+2]} != {after[i:i+2]}")
        before.clear()
        after.clear()
        super().check(name)


def radio_pair(elf, app):
    return RadioPair(elf, app, (*WINDOWS, (CONFIG, 1028), (TRIM, 20)), RadioPort)


def compare(elf, app):
    pair = radio_pair(elf, app)
    rng = random.Random(0x1E16D0C)
    for _ in range(32):
        trim = rng.randbytes(20)
        limits = bytes(sorted(rng.sample(range(50, 220), 31)))+bytes([rng.randrange(32)])
        registers = {address: rng.getrandbits(32) for address in PORTS}
        for cpu in pair.both:
            cpu.store(CONFIG+24, limits)
            cpu.store(TRIM, trim)
            cpu.regs.update(registers)
        pair.call("radio_apply_trim", 0x1E16BFC)
        pair.call("radio_pll_start", 0x1E16D0C, budget=100000)
        original = pair.factory.load(PLL, 81*12)
        require(pair.factory.regs[BASE] == PLL, "Channel table base")
        normal = pair.factory.regs[MODEM+8]
        pair.call("radio_pll_carrier", 0x1E17A12, budget=100000)
        require(pair.factory.regs[MODEM+8] & 0xfffff == 0xe0380, "Single-carrier DC")
        for i in range(81):
            control, divider, settle = pair.factory.read(PLL+12*i, "III")
            require(control & 3 == 0 and settle == 150, "PLL entry")
            require(abs(divider - (100+i/24)*2**20) < 1, "48 MHz divider")
        pair.call("radio_pll_restore", 0x1E17A86, budget=100000)
        require(pair.factory.regs[MODEM+8] == normal, "Restored DC")
        require(pair.factory.load(PLL, 81*12) == original, "Restored PLL")
    return pair.results()
