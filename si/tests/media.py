"""Synthetic removable media with the BR23 device operation table."""

from board import CONTROLLER
from diff_device import CLOSE, CONTROL, HANDLE, OPS, READ, WRITE
from diff_endpoint import STATE, Endpoint
from kernel import seed_scheduler
from machine import require
from usb import DEVICE, WORK

STORAGE = 0x19000
SECTORS = 0x1b000
NAME = 0x1d100
MASS_LOCK = CONTROLLER + 2044
TRANSFER = CONTROLLER + 820


class Media(Endpoint):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        seed_scheduler(self)
        self.auto_ack = True
        self.online = True
        self.present = True
        self.write(CONTROLLER+228, "I", STORAGE)
        self.write(CONTROLLER+384, "I", STATE)
        self.write(DEVICE+4, "I", WORK)
        self.write(STORAGE+60, "I", SECTORS)
        self.write(HANDLE, "III", 1, 0, OPS)
        self.write(OPS+12, "5I", READ, WRITE, 0, CONTROL, CLOSE)
        self.hook(self.symbols.get("device_open", 0x1E298E0), self.open_media)
        self.hook(CONTROL, self.control)
        self.hook(CLOSE, lambda handle, *_: self.events.append(("close", handle)))

    def open_media(self, name, arg, *_):
        self.events.append(("open", self.load(name, self.strlen(name)), arg))
        if not self.present:
            return 0
        self.write(HANDLE, "I", 1)
        return HANDLE

    def control(self, device, command, arg, _):
        require(device == HANDLE, "Unknown device")
        self.events.append(("control", command))
        if command == 108:
            self.write(arg, "I", self.online)
        else:
            raise AssertionError(f"Unexpected media command {command}")
        return 0
