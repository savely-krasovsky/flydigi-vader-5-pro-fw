"""Single pass of the motor update inside the SI application loop."""

from board import Board, CONTROLLER
from machine import RETURN

RUMBLE = CONTROLLER + 28
LEVELS = CONTROLLER + 58
LATCHES = CONTROLLER + 304
PROFILE = RUMBLE + 6
ADVANCE, END = 0x1E086EE, 0x1E08804


class Feedback(Board):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        if self.tracing:
            self.hook(END, lambda *_: self.cpu.set_reg("rets", RETURN))

    def advance(self):
        if self.tracing:
            self.cpu.set_reg(9, CONTROLLER)
            self.call(ADVANCE)
        else:
            self.call("rumble_tick")
