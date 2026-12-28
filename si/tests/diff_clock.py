"""Check BR23 PLL selection, bus dividers and voltage profile transitions."""

from diff_kernel import KernelPair
from flash import CLOCK, SFC, Standby
from machine import Machine, require
from timers import TIMER1

LIMITS, PLL, PROFILE, RATES = 0x6144, 0x1197C, 0x1199C, 0x119A4
WINDOWS = ((LIMITS, 80), (PLL, 56))
MHZ = 1000000


class ClockPlan(Machine):
    # A zero-rate request still reads the active profile and its limits.
    ordered_windows = WINDOWS


def compare(elf, app):
    pair = KernelPair(elf, app, WINDOWS, ClockPlan)
    pair.call("clock_select_profile", 0x1E2ED4C, 48000000)
    require(pair.factory.read(PROFILE, "B") == (3,), "Fixed voltage")
    pair.call("clock_enable_scaling", 0x1E2F0BA)
    # The system limit selects the first eligible row, independently of
    # the source limit. If none qualify, the last row is used.
    saved_limits = pair.factory.load(LIMITS, 80)
    for cpu in pair.both:
        for index, limit in enumerate((24, 96, 48, 72)):
            cpu.write(LIMITS + 20*index + 4, "I", limit*MHZ)
    for hz, profile in ((24*MHZ, 0), (24*MHZ + 1, 1), (48*MHZ, 1),
                        (96*MHZ, 1), (96*MHZ + 1, 3), (0xFFFFFFFF, 3)):
        pair.call("clock_select_profile", 0x1E2ED4C, hz)
        require(pair.factory.read(PROFILE, "B") == (profile,), "PLL voltage profile")
    for cpu in pair.both:
        cpu.store(LIMITS, saved_limits)
    for flash in (100, 50):
        for cpu in pair.both:
            for index in range(4):
                cpu.write(LIMITS+20*index+12, "I", flash*MHZ)
        for hz in (0, 32768, 24000001, 96000001, 120000001, 160000001, 192000001,
                   *(i*MHZ for i in range(1, 201))):
            pair.call("clock_select_profile", 0x1E2ED4C, hz)
            target = pair.call("clock_target", 0x1E2ED88, hz, result=True)
            pair.call("clock_find_pll", 0x1E2EDC8, target)
            if pair.factory.read(PLL, "I")[0] != 0xFFFFFFFF:
                pair.call("clock_plan", 0x1E2EE74, target, hz)
    # Check the target before PLL lookup, including profiles whose source
    # and system limits differ. SI's four shipped profiles have equal limits.
    saved = pair.factory.read(LIMITS, "5I")
    for cpu in pair.both:
        cpu.write(PROFILE, "B", 0)
    for source, system, flash in ((96, 120, 100), (120, 96, 100), (96, 96, 0),
                                  (0, 96, 100), (96, 0, 100)):
        for cpu in pair.both:
            cpu.write(LIMITS, "5I", source*MHZ, system*MHZ, 32*MHZ, flash*MHZ, 32*MHZ)
        for hz in (0, 1, 24*MHZ, 80*MHZ, 96*MHZ, 96*MHZ+1, 120*MHZ, 0xFFFFFFFF):
            target = pair.call("clock_target", 0x1E2ED88, hz, result=True)
            limit = min(source*MHZ, max(flash*MHZ, hz))
            expected = limit // hz * hz if hz else 0
            if hz > min(source, system)*MHZ:
                expected = 0xFFFFFFFF
            require(target == expected, "Clock limits and integer target")
    for cpu in pair.both:
        cpu.write(LIMITS, "5I", *saved)
    for source in (192, 137, 320, 480):
        for pre in (1, 2, 4, 8):
            for post in (1, 3, 5, 7):
                hz = source*MHZ//pre//post
                pair.call("clock_find_pll", 0x1E2EDC8, hz)
                require(pair.factory.read(PLL, "I") == (hz,), "PLL combination")
    # 192 MHz / 3 and 320 MHz / 5 both give 64 MHz. Keep the first
    # source in catalog order. A miss invalidates only the rate.
    for hz in (64*MHZ, 64*MHZ+1):
        pair.call("clock_find_pll", 0x1E2EDC8, hz)
        expected = hz if hz == 64*MHZ else 0xFFFFFFFF
        require(pair.factory.read(PLL, "I") == (expected,), "PLL rate on hit and miss")
        require(pair.factory.read(PLL+20, "B") == (0,) and pair.factory.read(PLL+24, "B") == (1,),
                "PLL first matching source and divider")
    # Each field stores the divisor minus one. An exhausted search on the
    # three-bit bus returns 8. Exercise the last valid full-width code too.
    for maximum in (7, 255):
        for divisor in range(1, maximum + 2):
            for offset in (-1, 0, 1):
                source = divisor * (MHZ + 1) + offset
                if maximum == 255 and source >= 256 * (MHZ + 1):
                    continue  # An eight-bit counter would wrap forever.
                status = pair.call("clock_divider", 0x1E2EE3E, source, MHZ, maximum,
                                   result=True)
                require(status == (divisor - 1 if offset < 0 else divisor),
                        f"Divider at {source} Hz with maximum {maximum}")
    for profile in range(4):
        for cpu in pair.both:
            cpu.write(PROFILE, "B", profile)
        limit = (96, 120, 160, 192)[profile]*MHZ
        for source in (0, limit, limit+1, 2*limit+1, 2*limit+2, 0xFFFFFFFF):
            value = pair.call("system_min_divider", 0x1E2EE5A, source, result=True)
            require(value == source // (limit+1), f"Profile {profile}, {source} Hz")
        for source in (96, 120, 160, 192, 320, 480):
            for target in (1, 12, 24, 48, 96, 160, 192):
                pair.call("clock_plan", 0x1E2EE74, source*MHZ, target*MHZ)

    class ChipReset(Exception):
        pass

    def reset(*args):
        raise ChipReset

    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("p33_reset", 0x198), reset)
        try:
            cpu.call(cpu.symbols.get("clock_plan", 0x1E2EE74), 192*MHZ, 0)
        except ChipReset:
            continue
        raise AssertionError("A zero system clock request must reset the chip")
    pair.check("Zero system clock")
    return pair.results()


class ClockPort(Standby):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys((CLOCK+4, CLOCK+8, 0x1E0040, 0x1E0044, 0x1E0200,
                                        SFC+16, TIMER1, TIMER1+4, TIMER1+8), 0xA535DC69))
        self.store(0x18700, b"sys\0spi\0")
        self.write(RATES, "III", 0, 0, 0)


def compare_switch(elf, app):
    class ClockPair(KernelPair):
        def check(self, name):
            super().check(name)
            a, b = self.both
            require(a.io == b.io, f"{name}: hardware access order")
            require(a.regs == b.regs and a.p33.regs == b.p33.regs, f"{name}: device state")
            for cpu in self.both:
                cpu.io.clear()

    pair = ClockPair(elf, app, (*WINDOWS, (0x7310+972, 8)), ClockPort)
    for cpu in pair.both:
        cpu.p33.regs[9] = 0xBF
        cpu.p33.regs[6] = 0xA2
    pair.call("pll_voltage", 0x1E2EF16)
    require(pair.factory.p33.regs[9] == 0xB0 and pair.factory.p33.regs[6] == 0xA5,
            "Fixed PLL voltage preserves unrelated analog bits")
    pair.call("clock_enable_scaling", 0x1E2F0BA)
    for mode in range(16):
        for cpu in pair.both:
            cpu.regs[SFC] = 1 | mode << 8
            cpu.oscillator_delay = mode
            for index in range(4):
                cpu.write(LIMITS+20*index+12, "I", 100*MHZ)
        pair.call("clock_start", 0x1E2F0C6, budget=30000)
        require(pair.factory.read(RATES, "III") == (192*MHZ, 64*MHZ, 24*MHZ), "Initial rates")
        expected = 50 if mode in (3, 5, 7, 9) else 100
        for index in range(4):
            require(pair.factory.read(LIMITS+20*index+12, "I") == (expected*MHZ,),
                    f"Flash limit for mode {mode} at profile {index}")
        pair.call("clock_read_status", 0x1E2F258)
    pair.call("clock_set", 0x1E2F008, 0x18704, 24*MHZ)
    for hz in (192, 96, 96, 24, 120, 137, 160, 192, 240, 47, 192):
        pair.call("clock_set", 0x1E2F008, 0x18700, hz*MHZ, budget=30000)
    return pair.results()
