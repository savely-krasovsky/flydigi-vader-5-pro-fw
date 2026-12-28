"""Drive the P33 charge comparators through timed polls and Main reports."""

from board import Board, controller, packet
from events import prepare_events, take_event
from kernel import seed_scheduler
from machine import require
from timers import HIGH_TICKS

CONFIG = 0x7200  # Scratch RAM for a ChargerConfig of the test
INPUT_POWER = controller("input_power")
INPUT_TIMER = controller("input_timer")
FULL_TIMER = controller("full_timer")
LDO5V, LVCMP, SOURCE = 0xA1, 0xA2, 0xA8
DETECT = 32


class Charging(Board):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        prepare_events(self)

    def prepare(self, off_filter=0):
        seed_scheduler(self)
        self.write(CONFIG, "6BH", 1, 0, 8, 2, 3, 0, off_filter)
        self.write(controller("charger"), "I", CONFIG)

    def p33_access(self, op, address, value):
        if address in (0x8098, 0xA0, 0xAF):
            super().p33_access(op, address, value)

    def poll(self):
        self.write(HIGH_TICKS, "I", self.read(HIGH_TICKS, "I")[0] + 1)
        self.call("timer_high_dispatch", budget=20000)
        notifications = list(self.events)
        while event := take_event(self):
            kind, tag, code, value = event
            require((kind, tag, value) == (4, 0x43484700, 0), "Invalid charger event")
            notifications.append(("charge", code))
        self.events[:] = notifications

    def link(self, flags=0, state=0):
        self.write(controller("flags"), "I", flags)
        self.write(controller("link_state"), "B", state)
        return self.transfer(packet(0x24))[10]
