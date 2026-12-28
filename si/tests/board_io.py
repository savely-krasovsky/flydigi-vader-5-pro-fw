"""Deliver Timer 1 on the real RTI path while PA14 is driven at startup."""

from addresses import at
from board import controller
from kernel import SCHEDULER
from led import Lights
from machine import IRQ_STACK, VECTORS, require
from timers import COUNTERS, LINE, start_timer_clock

WAKE_SAMPLES = at("wake_samples")
DISPLAY = at("board", "display_enabled")


class BoardIO(Lights):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.pulses = 0
        self.clock = False

    def p33_access(self, op, address, value):
        if not 0x8099 <= address <= 0x809D:
            super().p33_access(op, address, value)

    def prepare_clock(self):
        self.store(SCHEDULER, bytes(52))
        start_timer_clock(self, 24000000)
        self.cpu.irq_setup(VECTORS, 60)
        self.cpu.set_reg("icfg", 0x300)
        self.cpu.set_reg("ssp", IRQ_STACK)
        self.call_stack = 0x1B000
        self.clock = True
        self.io.clear()

    def run(self, count):
        if self.clock and self.read(COUNTERS, "I")[0] and not self.cpu.get_reg("icfg") & 255:
            require(self.pulses < 8, "Repeated timer interrupt")
            self.cpu.irq_line(LINE, 1)
            ran = super().run(1)
            self.cpu.irq_line(LINE, 0)
            self.pulses += 1
            return ran
        return super().run(count)

    def start_board(self, pins):
        self.pins[0] = pins
        self.write(controller("model_loaded"), "B", 0)
        self.pulses = 0
        self.io.clear()
        self.p33.accesses.clear()
        entries = self.cpu.get_reg("irq_entries")
        self.call("board_io_start", budget=12000)
        count = 0 if pins & 0x8000 else 2
        require(self.pulses == self.cpu.get_reg("irq_entries") - entries == count, "PA14 timing")
