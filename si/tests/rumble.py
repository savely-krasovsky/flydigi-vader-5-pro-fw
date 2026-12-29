"""Single pass of the motor update inside the SI application loop."""

from addresses import at
from board import CONTROLLER, Board, controller
from machine import RETURN

BAND_LEVELS = ((at("wireless_level"), 1), (at("usb_level"), 1))
RUMBLE = controller("rumble")
LEVELS = controller("motors")
LATCHES = controller("motor[0].active"), controller("motor[1].active")
PROFILE = controller("rumble.profile")
# The factory code has rumble_tick within gamepad_service.
ADVANCE, END = at("gamepad_service") + 0x236, at("gamepad_service") + 0x34C


class Feedback(Board):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        if self.factory:
            self.hook(END, lambda *_: self.cpu.set_reg("rets", RETURN))

    def advance(self):
        if self.factory:
            self.cpu.set_reg(9, CONTROLLER)
            self.call(ADVANCE)
        else:
            self.call("rumble_tick")
