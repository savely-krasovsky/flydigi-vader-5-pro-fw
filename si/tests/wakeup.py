"""BR23 wake pins and RTC IRQ entry with both P33 banks."""

from board import CONTROLLER
from flash import Standby
from kernel import seed_scheduler
from machine import VECTORS, require

RTC = 0x1E3E04
PIN_TABLE = 0x72DC
PROFILES = 0x1E15258
IRQ = 10


class Wakeup(Standby):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs[RTC] = 0
        self.regs.update(dict.fromkeys(range(0x1E5020, 0x1E50E1, 64), 0))

    def configure(self, variant=0):
        seed_scheduler(self)
        profiles = self.symbols.get("wake_profiles", PROFILES)
        self.call(self.symbols.get("wake_configure", 0x1E0E280), profiles + variant * 48)
        require(self.read(VECTORS + IRQ * 4, "I") == (self.symbols.get("wake_irq", 0x1E0CB10),),
                "RTC vector")
        self.write(CONTROLLER + 404, "2I", self.symbols.get("charger_input_wake", 0x1E0B24C),
                   self.symbols.get("charger_full_wake", 0x1E0B26A))
