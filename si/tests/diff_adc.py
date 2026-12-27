"""ADC mux, boot trim, scan history and the two cooperating interrupts."""

from collections import Counter

from app_stages import ADC_SETUP, CONFIGURATION, FRAME, stage
from board import CONTROLLER
from diff_board_start import BoardStartup
from diff_boot import BOOT
from diff_kernel import KernelPair
from diff_reset import load_image
from machine import VECTORS, require
from sleep import POWER

ADC, RESULT, TIMER3 = 0x1E3100, 0x1E3104, 0x1E0700
TICK, READY = 7, 23
SLOT, LEVEL, LAST = CONTROLLER+65, CONTROLLER+66, CONTROLLER+160
CHANNELS, HISTORY = CONTROLLER+1820, CONTROLLER+2860
BATTERY, REFERENCE, UNUSED = 0x50000F, 15, 0xFFFFFFFF
WINDOWS = ((SLOT, 2), (LAST, 2), (POWER+65, 1), (CHANNELS, 72), (HISTORY, 128), (0x2932, 2))


class Conversions(BoardStartup):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys((ADC, RESULT, TIMER3, TIMER3+4, TIMER3+8,
                                        0x1E1964, 0x1E19EC), 0))
        self.samples = None

    def mmio(self, address, width, write, value):
        if self.samples is not None and not write:
            if address == ADC and self.regs[ADC] & 16:
                self.regs[ADC] |= 128
            if address == RESULT:
                self.regs[RESULT] = next(self.samples)
        result = super().mmio(address, width, write, value)
        if address == ADC and write and value & 64:
            self.regs[ADC] &= ~0xC0
        return result

    def start_adc(self, trim, samples):
        self.write(BOOT+30, "H", trim)
        self.samples = iter(samples)
        self.cpu.del_breakpoint(stage(self, ADC_SETUP))
        stop = stage(self, CONFIGURATION)
        self.cpu.add_breakpoint(stop)
        require(self.resume(self.cpu.pc, 400000, (stop,)) == stop, "Calibration")
        require(self.cpu.get_reg("sp") == self.call_stack - FRAME, "Core ADC frame")
        require(next(self.samples, None) is None, "Unused trim samples")
        self.samples = None
        require(self.read(VECTORS+4*READY, "I") == (self.symbols.get("adc_irq", 0x1E0C2C6),),
                "ADC vector")
        require(self.read(VECTORS+4*TICK, "I") == (self.symbols.get("adc_timer_irq", 0x398),),
                "Scan vector")


class AdcPair(KernelPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, WINDOWS, Conversions)
        load_image(self.rebuilt, elf)

    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.io == b.io, f"{name}: ADC access order")
        require(a.regs == b.regs and a.p33.regs == b.p33.regs, f"{name}: ADC registers")
        for cpu in self.both:
            cpu.io.clear()


def compare(elf, app):
    pair = AdcPair(elf, app)
    for cpu in pair.both:
        cpu.store(CHANNELS, b"\xff"*72)
        cpu.write(LAST, "H", 0x369)
    for channel in (BATTERY, REFERENCE, BATTERY, *range(10)):
        pair.call("adc_add", 0x1E0E2D8, channel)
    channels = [15 | bank << 16 | pin << 20 for bank in range(16) for pin in range(8)]
    for channel in (*range(16), *channels, 0x1000E, 0x1F, 0xFFFF, 0xFFFFF):
        previous, = pair.factory.read(LAST, "H")
        value = pair.call("adc_sample", 0x1E0C1EA, channel, result=True)
        require(value == previous and pair.factory.read(LAST, "H") == (0xFFFF,),
                f"Conversion pipeline for {channel:#x}")
    for mask in range(256):
        for cpu in pair.both:
            for slot in range(8):
                cpu.write(CHANNELS + slot*8, "I", slot if mask & (1 << slot) else UNUSED)
        for slot in range(8):
            # The scan falls back to slot zero without checking whether it is populated.
            expected = next((i for i in range(slot+1, 8) if mask & (1 << i)), 0)
            found = pair.call("adc_next", 0x1E0C1A0, slot, result=True)
            require(found == expected, f"ADC scan from {slot}, channel mask {mask:#x}")
    return pair.results()


def compare_trim(elf, app):
    counts = Counter()
    coverage = set()
    for trim, ref, steps, expected in ((0, 584, (350, 351), 1), (0x100, 584, (350,), 0),
                                       (0x300, 584, (350, 367), 1), (0x3F0, 584, (300,)*8, 8),
                                       (0, 0, (351,)*8, 8)):
        pair = AdcPair(elf, app)
        samples = [sample for value in steps for sample in [ref]*10 + [value]*10]
        for cpu in pair.both:
            cpu.setup_board()
            cpu.start_adc(trim, samples)
        pair.check("adc_start")
        require(pair.factory.read(LEVEL, "B") == (expected,), "Trim threshold")
        require(pair.factory.read(POWER+65, "B") == (expected,), "Sleep setting")
        counts.update(pair.counts)
        coverage.update(pair.factory.coverage())
    # A high-bit test value distinguishes signed truncation from an
    # unsigned divider or a floor, even when normal rates agree.
    pair = AdcPair(elf, app)
    for cpu in pair.both:
        cpu.setup_board()
        cpu.write(0x119A8, "i", -80001)
        cpu.start_adc(0, [584]*10 + [351]*10)
    pair.check("adc_clock")
    require(pair.factory.regs[TIMER3+8] == 0xFFFFFFFE, "Signed Timer3 period")
    counts.update(pair.counts)
    coverage.update(pair.factory.coverage())
    return counts, coverage


def compare_scan(elf, app):
    pair = AdcPair(elf, app)
    for cpu in pair.both:
        cpu.setup_board()
        cpu.start_adc(0, [584]*10 + [351]*10)
        cpu.interrupt(TICK)
    pair.check("ADC busy")
    for i in range(65):
        sample = (13+311*i) & 1023
        for cpu in pair.both:
            cpu.regs[RESULT] = sample
            cpu.interrupt(READY)
        pair.check("ADC result")
        require(pair.factory.read(LAST, "H") == (sample,), "Latched conversion")
        if i == 5:
            for cpu in pair.both:
                cpu.write(CHANNELS+64, "I", 8)
                cpu.interrupt(TICK)
                cpu.write(CHANNELS+64, "I", UNUSED)
            pair.check("Exclusive conversion")
        slot, = pair.factory.read(SLOT, "B")
        for cpu in pair.both:
            cpu.interrupt(TICK)
        pair.check("ADC scan")
        window = pair.factory.read(HISTORY+16*slot, "8H")
        require(window[-1] == sample, "ADC sample appended")
        require(pair.factory.read(CHANNELS+8*slot+4, "H") == (sum(window),), "ADC window sum")

    # Exercise every history row, including the transition back to slot 0.
    # A previous conversion can still carry the 16-bit pending marker.
    for slot in range(8):
        history = (1, 0xffff, 2, 3, 4, 5, 6, 7)
        sample = 300 + slot
        for cpu in pair.both:
            for index in range(8):
                cpu.write(CHANNELS + 8 * index, "I", index)
            cpu.write(SLOT, "B", slot)
            cpu.write(HISTORY + 16 * slot, "8H", *history)
            cpu.regs[RESULT] = sample
            cpu.interrupt(READY)
            cpu.interrupt(TICK)
        pair.check("ADC full scan")
        expected = (*history[1:], sample)
        require(pair.factory.read(HISTORY + 16 * slot, "8H") == expected, "Newest sample last")
        require(pair.factory.read(CHANNELS + 8 * slot + 4, "H") == (sum(expected) & 0xffff,),
                "16-bit sample sum")
        require(pair.factory.read(SLOT, "B") == ((slot + 1) % 8,), "Next channel")
    return pair.results()
