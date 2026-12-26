"""Check BR23 PLL selection, bus dividers and voltage profile transitions."""

from diff_kernel import KernelPair
from machine import require

LIMITS, PLL, PROFILE, RATES = 0x6144, 0x1197C, 0x1199C, 0x119A4
WINDOWS = ((LIMITS, 80), (PLL, 56))
MHZ = 1000000


def compare(elf, app):
    pair = KernelPair(elf, app, WINDOWS)
    pair.call("clock_select_profile", 0x1E2ED4C, 48000000)
    require(pair.factory.read(PROFILE, "B") == (3,), "Fixed voltage")
    pair.call("clock_enable_scaling", 0x1E2F0BA)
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
    for source in (192, 137, 320, 480):
        for pre in (1, 2, 4, 8):
            for post in (1, 3, 5, 7):
                hz = source*MHZ//pre//post
                pair.call("clock_find_pll", 0x1E2EDC8, hz)
                require(pair.factory.read(PLL, "I") == (hz,), "PLL combination")
    for profile in range(4):
        for cpu in pair.both:
            cpu.write(PROFILE, "B", profile)
        for source in (96, 120, 160, 192, 320, 480):
            for target in (1, 12, 24, 48, 96, 160, 192):
                pair.call("clock_plan", 0x1E2EE74, source*MHZ, target*MHZ)
    return pair.results()


def compare_switch(elf, app):
    from flash import CLOCK, SFC, Standby
    from timers import TIMER1

    class ClockPort(Standby):
        def __init__(self, **options):
            super().__init__(**options)
            self.regs.update(dict.fromkeys((CLOCK+4, CLOCK+8, 0x1E0040, 0x1E0044, 0x1E0200,
                                            SFC+16, TIMER1, TIMER1+4, TIMER1+8), 0xA535DC69))
            self.store(0x18700, b"sys\0spi\0")
            self.write(RATES, "III", 0, 0, 0)

    class ClockPair(KernelPair):
        def check(self, name):
            super().check(name)
            a, b = self.both
            require(a.io == b.io, f"{name}: hardware access order")
            require(a.regs == b.regs and a.p33.regs == b.p33.regs, f"{name}: device state")
            for cpu in self.both:
                cpu.io.clear()

    pair = ClockPair(elf, app, (*WINDOWS, (0x7310+972, 8)), ClockPort)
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
        require(pair.factory.read(LIMITS+12, "I") == (expected*MHZ,), "Flash limit")
        pair.call("clock_read_status", 0x1E2F258)
    pair.call("clock_set", 0x1E2F008, 0x18704, 24*MHZ)
    for hz in (192, 96, 96, 24, 120, 137, 160, 192, 240, 47, 192):
        pair.call("clock_set", 0x1E2F008, 0x18700, hz*MHZ, budget=30000)
    return pair.results()
