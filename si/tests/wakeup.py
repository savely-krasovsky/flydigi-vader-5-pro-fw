"""BR23 wake pins and RTC IRQ entry with both P33 banks."""

from addresses import at, field, size
from board import controller
from flash import Standby
from kernel import seed_scheduler
from machine import VECTORS, require
from pointers import LinkedAddress
from timers import POOL

RTC = 0x1E3E04
PIN_TABLE = at("wake_pins")
WAKE_WINDOWS = ((PIN_TABLE, size("wake_pins")), (at("sbc_bank"), 1),
                (at("charge_attributes"), 1), (at("input_attributes"), 1))
ACTIVE_WAKE = at("active_wake")
BOARD_PINS = at("board_pins")
IRQ = 10
CHARGER_WAKE = controller("on_input_wake")
CHARGER_CALLBACKS = ("charger_input_wake", "charger_full_wake")


def bind_wake_profiles(pair):
    factory, rebuilt = pair.both
    for index in range(2):
        profile = at("wake_profiles", f"[{index}]")
        pair.bind_pointer(ACTIVE_WAKE, LinkedAddress(factory.at(profile), rebuilt.at(profile)))


def bind_charger_wake(pair, *, swapped=False):
    callbacks = reversed(CHARGER_CALLBACKS) if swapped else CHARGER_CALLBACKS
    for index, name in enumerate(callbacks):
        pair.bind_pointer(CHARGER_WAKE + 4 * index, name)

    # Each of the two static timers can poll either comparator. Only
    # Timer.callback holds a relocated code pointer.
    for slot in (POOL, at("timer_pool", "[1]")):
        pair.bind_pointer(slot + field("Timer.callback"), "charger_sample_input")
        pair.bind_pointer(slot + field("Timer.callback"), "charger_sample_full")


def check_board_wake(cpu, alternate):
    # Record 123 chooses the profile. Both tables point to the same
    # fixed pin records for PA15 and USB D+, even after a soft shutdown.
    profile = cpu.at(at("wake_profiles", "[0]" if alternate else "[1]"))
    require(cpu.read(ACTIVE_WAKE, "I") == (profile,), "Active wake profile")
    require(cpu.read(profile, "8I") == (0, cpu.at(BOARD_PINS), cpu.at(at("board_pins", "[1]")),
                                       0, 0, 0, 0, 0), "Board wake routes")
    pins = bytes((0, 0, 2, 15, 1, 1, 2, 61))
    require(cpu.load(BOARD_PINS, 8) == cpu.load(at("wake_pins", "[1]"), 8) == pins,
            "PA15 and D+ channels")
    require(cpu.p33.regs[0xC1] & 63 == 15 and cpu.p33.regs[0xC2] & 63 == 56, "P33 pin selectors")


class Wakeup(Standby):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs[RTC] = 0
        self.regs.update(dict.fromkeys(range(0x1E5020, 0x1E50E1, 64), 0))

    def configure(self, variant=0):
        seed_scheduler(self)
        self.call("wake_configure", at("wake_profiles", f"[{variant}]"))
        require(self.read(VECTORS + IRQ * 4, "I") == (self.symbols["wake_irq"],),
                "RTC vector")
        callbacks = (self.symbols[name] for name in CHARGER_CALLBACKS)
        self.write(CHARGER_WAKE, "2I", *callbacks)
