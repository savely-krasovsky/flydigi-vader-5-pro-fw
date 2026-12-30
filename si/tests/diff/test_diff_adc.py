"""ADC mux, boot trim, scan history and the two cooperating interrupts."""

from collections import Counter

from addresses import at
from app_stages import ADC_SETUP, CONFIGURATION, check_frame, stage
from board import controller
from machine import VECTORS, require
from test_diff_board_start import BoardStartup, compare_io
from test_diff_kernel import KernelPair
from test_diff_reset import load_image
from test_diff_startup import debug_bounds

ADC, RESULT, TIMER3 = 0x1E3100, 0x1E3104, 0x1E0700
TICK, READY = 7, 23
P3_ANA_CON4 = 4
PMU_ENABLE, PMU_INPUT, PMU_VBAT = 1, 7 << 1, 5 << 1
SLOT, LEVEL, LAST = controller("adc_slot"), controller("weak_level"), controller("adc_result")
CHANNELS, HISTORY = controller("adc_scan"), controller("adc_samples")
BATTERY, REFERENCE, UNUSED = 0x50000F, 15, 0xFFFFFFFF
WINDOWS = ((SLOT, 2), (LAST, 2), (at("power", "weak_level"), 1),
           (CHANNELS, 72), (HISTORY, 128), (at("reference_count"), 2))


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
        self.write(at("boot_info", "trim"), "H", trim)
        self.samples = iter(samples)
        self.cpu.del_breakpoint(stage(self, ADC_SETUP))
        stop = stage(self, CONFIGURATION)
        self.cpu.add_breakpoint(stop)
        require(self.resume(self.cpu.pc, 400000, (stop,)) == stop, "Calibration")
        check_frame(self, self.call_stack, "Core ADC frame")
        require(next(self.samples, None) is None, "Unused trim samples")
        self.samples = None
        require(self.read(VECTORS+4*READY, "I") == (self.symbols["adc_isr"],),
                "ADC vector")
        require(self.read(VECTORS+4*TICK, "I") == (self.symbols["adc_timer_irq"],),
                "Scan vector")


class AdcPair(KernelPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, WINDOWS, Conversions)
        load_image(self.rebuilt, elf)

    def setup_board(self):
        for cpu in self.both:
            cpu.setup_board()
        compare_io(*self.both, "Board registers and SPI")
        for cpu in self.both:
            cpu.io.clear()
            # compare_io checked these against the bounds of each image.
            cpu.regs.update(dict.fromkeys(debug_bounds(cpu), 0))

    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.io == b.io, f"{name}: ADC access order")
        require(a.regs == b.regs and a.p33.regs == b.p33.regs, f"{name}: ADC registers")
        for cpu in self.both:
            cpu.io.clear()


def test_adc(elf, app):
    pair = AdcPair(elf, app)
    for cpu in pair.both:
        cpu.store(CHANNELS, b"\xff"*72)
        cpu.write(LAST, "H", 0x369)
    # The factory code discards the slot index. Compare the full queue here.
    for channel in (BATTERY, REFERENCE, BATTERY, *range(10)):
        pair.call("adc_add_sample_ch", channel)
    channels = [15 | bank << 16 | pin << 20 for bank in range(16) for pin in range(8)]
    for channel in (*range(16), *channels, 0x1000E, 0x1F, 0xFFFF, 0xFFFFF):
        previous, = pair.factory.read(LAST, "H")
        value = pair.call("adc_sample", channel, result=True)
        require(value == previous and pair.factory.read(LAST, "H") == (0xFFFF,),
                f"Conversion pipeline for {channel:#x}")
    # The 16-bit latch must be zero-extended into the 32-bit return register.
    for cpu in pair.both:
        cpu.write(LAST, "H", 0x8001)
    require(pair.call("adc_sample", BATTERY, result=True) == 0x8001, "Zero-extended ADC result")
    for mask in range(256):
        for cpu in pair.both:
            for slot in range(8):
                cpu.write(controller(f"adc_scan.slots[{slot}].channel"), "I",
                          slot if mask & (1 << slot) else UNUSED)
        for slot in range(8):
            # The scan falls back to slot zero without checking whether it is populated.
            expected = next((i for i in range(slot+1, 8) if mask & (1 << i)), 0)
            found = pair.call("adc_get_next_ch", slot, result=True)
            require(found == expected, f"ADC scan from {slot}, channel mask {mask:#x}")
    return pair.results()


def test_trim(elf, app):
    counts = Counter()
    coverage = set()
    for trim, ref, steps, expected in ((0, 584, (350, 351), 1), (0x100, 584, (350,), 0),
                                       (0x300, 584, (350, 367), 1), (0x3F0, 584, (300,)*8, 8),
                                       (0, 0, (351,)*8, 8)):
        pair = AdcPair(elf, app)
        samples = [sample for value in steps for sample in [ref]*10 + [value]*10]
        pair.setup_board()
        for cpu in pair.both:
            # Stale history must not contribute to the first battery report.
            cpu.store(HISTORY, b"\xa5" * 128)
            cpu.write(SLOT, "B", 1)
            cpu.write(at("reference_count"), "H", 7)
            cpu.start_adc(trim, samples)
        pair.check("adc_init")
        require(pair.factory.load(HISTORY, 128) == bytes(128), "Reset all eight ADC histories")
        require(pair.factory.read(SLOT, "B") == (1,) and
                pair.factory.read(at("reference_count"), "H") == (7,), "Keep ADC scan phase")
        require(pair.factory.read(LEVEL, "B") == (expected,), "Trim threshold")
        require(pair.factory.read(at("power", "weak_level"), "B") == (expected,), "Sleep setting")
        counts.update(pair.counts)
        coverage.update(pair.factory.coverage())
    # A high-bit test value distinguishes signed truncation from an
    # unsigned divider or a floor, even when normal rates agree.
    pair = AdcPair(elf, app)
    pair.setup_board()
    for cpu in pair.both:
        cpu.write(at("peripheral_rate"), "i", -80001)
        cpu.start_adc(0, [584]*10 + [351]*10)
    pair.check("adc_clock")
    require(pair.factory.regs[TIMER3+8] == 0xFFFFFFFE, "Signed Timer3 period")
    counts.update(pair.counts)
    coverage.update(pair.factory.coverage())
    return counts, coverage


def test_scan(elf, app):
    pair = AdcPair(elf, app)
    pair.setup_board()
    for cpu in pair.both:
        cpu.start_adc(0, [584]*10 + [351]*10)
        cpu.interrupt(TICK)
    pair.check("ADC busy")
    pmu = pair.factory.p33.regs
    mask = PMU_ENABLE | PMU_INPUT
    require(pmu[P3_ANA_CON4] & mask == PMU_VBAT | PMU_ENABLE, "VBAT selected with PMU enabled")
    for i in range(65):
        sample = (13+311*i) & 1023
        for cpu in pair.both:
            cpu.regs[RESULT] = sample
            cpu.interrupt(READY)
        pair.check("ADC result")
        require(pmu[P3_ANA_CON4] & mask == PMU_ENABLE, "IRQ selects PMU input 0")
        require(pair.factory.read(LAST, "H") == (sample,), "Latched conversion")
        if i == 5:
            for cpu in pair.both:
                cpu.write(controller("adc_scan.exclusive"), "I", 8)
                cpu.interrupt(TICK)
                cpu.write(controller("adc_scan.exclusive"), "I", UNUSED)
            pair.check("Exclusive conversion")
        slot, = pair.factory.read(SLOT, "B")
        for cpu in pair.both:
            cpu.interrupt(TICK)
        pair.check("ADC scan")
        # The first tick starts a reference conversion. The next twenty
        # are for the battery, even when an exclusive conversion intervenes.
        expected_slot = 1 if i % 21 == 0 else 0
        require(pair.factory.read(SLOT, "B") == (expected_slot,), "ADC reference interval")
        window = pair.factory.read(controller(f"adc_samples[{slot}]"), "8H")
        require(window[-1] == sample, "ADC sample appended")
        require(pair.factory.read(controller(f"adc_scan.slots[{slot}].sum"), "H") == (sum(window),),
                "ADC window sum")

    # Exercise every history row, including the transition back to slot 0.
    # A previous conversion can still carry the 16-bit pending marker.
    for slot in range(8):
        history = (1, 0xffff, 2, 3, 4, 5, 6, 7)
        sample = 300 + slot
        for cpu in pair.both:
            for index in range(8):
                cpu.write(controller(f"adc_scan.slots[{index}].channel"), "I", index)
            cpu.write(SLOT, "B", slot)
            cpu.write(controller(f"adc_samples[{slot}]"), "8H", *history)
            cpu.regs[RESULT] = sample
            cpu.interrupt(READY)
            cpu.interrupt(TICK)
        pair.check("ADC full scan")
        expected = (*history[1:], sample)
        require(pair.factory.read(controller(f"adc_samples[{slot}]"), "8H") == expected,
                "Newest sample last")
        total, = pair.factory.read(controller(f"adc_scan.slots[{slot}].sum"), "H")
        require(total == sum(expected) & 0xffff, "16-bit sample sum")
        require(pair.factory.read(SLOT, "B") == ((slot + 1) % 8,), "Next channel")
    return pair.results()
