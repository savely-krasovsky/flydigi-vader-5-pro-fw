"""Timer 0 drives one comparator sample per millisecond during charger startup."""

from board import CONTROLLER
from charging import DETECT, LDO5V, LVCMP
from flash import TIMER0
from kernel import seed_scheduler
from machine import require
from power_cycle import PowerCycle

BOARD_CHARGER = 0x2920
TRIM = 0x69DE
ONLINE = CONTROLLER + 760


class ChargerStart(PowerCycle):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        seed_scheduler(self)
        self.periods = []

    def sample(self, value):
        for address, bit in ((LDO5V, 1), (LVCMP, 2)):
            self.p33.regs[address] = self.p33.regs.get(address, 0) & ~DETECT
            if value & bit:
                self.p33.regs[address] |= DETECT

    def prepare(self, samples, trim):
        require(len(samples) == 20, "Expected 20 charger samples")
        self.periods.clear()
        self.samples = iter(samples)
        self.sample(next(self.samples))
        self.write(TRIM, "H", trim)

    def mmio(self, address, width, write, value):
        if write and address == TIMER0 and value == 9:
            self.periods.append(self.regs[TIMER0 + 8])
            self.sample(next(self.samples, 0))
        return super().mmio(address, width, write, value)
