"""BR23 wake pins and RTC IRQ entry with both P33 banks."""

from board import CONTROLLER
from flash import Standby
from kernel import seed_scheduler
from machine import VECTORS, require
from timers import POOL

RTC = 0x1E3E04
PIN_TABLE = 0x72DC
ACTIVE_WAKE = 0x6D90
BOARD_PINS = 0x2928
PROFILES = 0x1E15258
IRQ = 10
CHARGER_WAKE = CONTROLLER + 404
CHARGER_CALLBACKS = ((0x1E0B24C, "charger_input_wake"), (0x1E0B26A, "charger_full_wake"))


def bind_charger_wake(pair, *, swapped=False):
    callbacks = reversed(CHARGER_CALLBACKS) if swapped else CHARGER_CALLBACKS
    for index, (original, name) in enumerate(callbacks):
        pair.bind_pointer(CHARGER_WAKE + 4 * index, original, name)

    # Each of the two static timers can poll either comparator. Only
    # Timer.callback at offset eight holds a relocated code pointer.
    for slot in (POOL, POOL + 32):
        pair.bind_pointer(slot + 8, 0x1E0C33E, "charger_sample_input")
        pair.bind_pointer(slot + 8, 0x1E0C52A, "charger_sample_full")


def check_board_wake(cpu, alternate):
    # Record 123 chooses the profile. Both tables point to the same
    # fixed pin records for PA15 and USB D+, even after a soft shutdown.
    profile = cpu.symbols.get("wake_profiles", PROFILES) + (0 if alternate else 48)
    require(cpu.read(ACTIVE_WAKE, "I") == (profile,), "Active wake profile")
    require(cpu.read(profile, "8I") == (0, BOARD_PINS, BOARD_PINS + 4, 0, 0, 0, 0, 0),
            "Board wake routes")
    pins = bytes((0, 0, 2, 15, 1, 1, 2, 61))
    require(cpu.load(BOARD_PINS, 8) == cpu.load(PIN_TABLE + 4, 8) == pins, "PA15 and D+ channels")
    require(cpu.p33.regs[0xC1] & 63 == 15 and cpu.p33.regs[0xC2] & 63 == 56, "P33 pin selectors")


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
        callbacks = (self.symbols.get(name, original) for original, name in CHARGER_CALLBACKS)
        self.write(CHARGER_WAKE, "2I", *callbacks)
