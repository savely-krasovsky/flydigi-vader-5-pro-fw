"""Trace every instruction while the serial flash controller is disabled."""

from addresses import at
from board import controller
from sleep import Peripherals

CACHE = 0x101000
SFC = 0x1F0200
ROUTE = 0x1E5118
PORT_D = 0x1E50C8
PINS = controller("flash_pins")


class Flash(Peripherals):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs.update({CACHE: 32, SFC: 1, SFC + 4: 0, ROUTE: 0})
        self.regs.update(dict.fromkeys(range(PORT_D, PORT_D + 28, 4), 0))
        self.cache_delay = self.busy_delay = 0
        self.changes = {}

    def mmio(self, address, width, write, value):
        if write and address == SFC:
            self.changes[self.cpu.steps] = bool(value & 1)
        if not write and address == CACHE and self.cache_delay:
            self.cache_delay -= 1
            return 0
        if not write and address == SFC and self.busy_delay:
            self.busy_delay -= 1
            return self.regs[SFC] | (1 << 31)
        return super().mmio(address, width, write, value)

    def fetch_with_sfc_off(self, pc):
        raise AssertionError(f"Fetch at {pc:#x} while flash is off")

    def run(self, count):
        active = self.regs[SFC] & 1
        start = self.cpu.steps
        self.changes.clear()
        trace = self.cpu.run_raw_trace(count)
        n, rows = trace
        if not active or self.changes:
            for step, pc in enumerate(rows[:n * 20:20], start):
                if not active and (pc & 0x1FFFFFF) >= 0x30000:
                    self.fetch_with_sfc_off(pc)
                active = self.changes.get(step, active)
        return self.record(trace)


DIVIDER = 0x1E0008
CLOCK = 0x1E000C
TIMER0 = 0x1E0400
PLED = 0x1E5200
CHARGER = at("charger_control")


class Standby(Flash):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs.update(dict.fromkeys((DIVIDER, CLOCK, TIMER0, TIMER0 + 4, TIMER0 + 8, PLED), 0))
        self.oscillator_delay = 0
        self.pmu_delay = 0

    def mmio(self, address, width, write, value):
        if address == TIMER0 and not write and self.regs[address] & 1:
            if self.oscillator_delay:
                self.oscillator_delay -= 1
            else:
                self.regs[address] |= 0x8000
        return super().mmio(address, width, write, value)

    def p33_access(self, op, address, value):
        super().p33_access(op, address, value)
        if op == 0x80 and address == 0x35 and self.pmu_delay:
            self.pmu_delay -= 1
            if not self.pmu_delay:
                self.p33.regs[address] &= ~1
