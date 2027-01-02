"""BR23 indirect USB register bus, with a separate bank per endpoint."""

from addresses import field
from board import controller
from machine import require
from wakeup import Wakeup

CONTROL, COMMAND = 0x1E1800, 0x1E1804
COUNT, ADDRESS = 0x1E1808, 0x1E181C
IO = 0x1E5100
WORK = 0x1A000
DEVICE = WORK + field("UsbWorkspace.device")
READ, ACK = 1 << 14, 1 << 15
INDEX = 14


def check_usb_inputs(cpu, old_io, old_control, *, dp_pullup):
    # The USB pair is disconnected from the PHY and both pins are digital
    # inputs. Only the shutdown sequence leaves the D+ pull-up enabled.
    inputs = 3 << 2
    pulls = 15 << 4
    digital = 3 << 9
    gpio = (1 << 8) | (1 << 11)
    expected = (old_io & ~pulls) | inputs | digital | gpio | (dp_pullup << 6)
    require(cpu.regs[IO] == expected and cpu.regs[CONTROL] == old_control & ~1,
            "USB pin directions, pulls and PHY power")


class UsbRegisters:
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs.update(dict.fromkeys(range(COUNT, ADDRESS+36, 4), 0))
        self.usb = {}
        self.transfers = []
        self.delay = 0
        self.pending = None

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


class Usb(UsbRegisters, Wakeup):
    """Start an isolated USB test with the controller and work area ready."""

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs[CONTROL] = 5
        self.write(controller("usb"), "I", WORK)
        self.regs[0x1E5000] = 0
