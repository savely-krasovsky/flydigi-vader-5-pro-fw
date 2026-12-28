"""Timer 0 drives one comparator sample per millisecond during charger startup."""

from addresses import at
from board import controller
from charging import DETECT, LDO5V, LVCMP
from flash import TIMER0
from kernel import seed_scheduler
from machine import require
from power_cycle import PowerCycle

BOARD_CHARGER = at("charger_config")
TRIM = at("boot_info", "trim")
ONLINE = controller("charger_online")


class ChargerStart(PowerCycle):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        seed_scheduler(self)
        self.periods = []
        self.clocks = []

    def strcmp(self, left, right, *_):
        # Clock queries reach ROM even for two identical timer names.
        if self.load(left, 6) == b"timer\0":
            self.clocks.append((left, right))
        return super().strcmp(left, right)

    def sample(self, value):
        for address, bit in ((LDO5V, 1), (LVCMP, 2)):
            self.p33.regs[address] = self.p33.regs.get(address, 0) & ~DETECT
            if value & bit:
                self.p33.regs[address] |= DETECT

    def prepare(self, samples, trim, next_rate=None):
        self.next_rate = next_rate
        require(len(samples) == 20, "Expected 20 charger samples")
        self.periods.clear()
        self.clocks.clear()
        self.samples = iter(samples)
        self.sample(next(self.samples))
        self.write(TRIM, "H", trim)

    def mmio(self, address, width, write, value):
        if write and address == TIMER0 and value == 9:
            self.periods.append(self.regs[TIMER0 + 8])
            if len(self.periods) == 10 and self.next_rate is not None:
                self.write(at("timer_rate"), "I", self.next_rate)
            self.sample(next(self.samples, 0))
        return super().mmio(address, width, write, value)
