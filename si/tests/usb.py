"""BR23 indirect USB register bus, with a separate bank per endpoint."""

from board import CONTROLLER
from wakeup import Wakeup

CONTROL, COMMAND = 0x1E1800, 0x1E1804
IO = 0x1E5100
WORK = 0x1A000
DEVICE = WORK + 512
READ, ACK = 1 << 14, 1 << 15
INDEX = 14


class Usb(Wakeup):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.usb = {}
        self.transfers = []
        self.delay = 0
        self.pending = None
        self.regs[CONTROL] = 5
        self.write(CONTROLLER + 412, "I", WORK)
        self.regs[0x1E5000] = 0

    def mmio(self, address, width, write, value):
        if address == COMMAND and self.regs[CONTROL] & 4:
            if write:
                self.pending = value
            elif self.pending is not None:
                if self.delay:
                    self.delay -= 1
                else:
                    request = self.pending
                    self.pending = None
                    register = request >> 8 & 63
                    index = self.usb.get(INDEX, 0)
                    key = register if register < 16 else (index, register)
                    if request & READ:
                        data = self.usb.get(key, 0)
                    else:
                        data = self.usb[key] = request & 255
                    self.transfers.append((key, bool(request & READ), data))
                    self.regs[COMMAND] = (request & 0xFF00) | ACK | data
        return super().mmio(address, width, write, value)
