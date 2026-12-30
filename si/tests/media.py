"""Synthetic removable media with the BR23 device operation table."""

from addresses import field
from board import controller
from kernel import seed_scheduler
from machine import require
from test_diff_device import CLOSE, CONTROL, HANDLE, OPS, READ, WRITE
from test_diff_endpoint import STATE, Endpoint
from usb import DEVICE, WORK

STORAGE = 0x19000
SECTORS = 0x1b000
NAME = 0x1d100
MASS_LOCK = controller("mass_lock")
TRANSFER = controller("mass_transfer")


class Media(Endpoint):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        seed_scheduler(self)
        self.auto_ack = True
        self.online = True
        self.present = True
        self.write(controller("mass"), "I", STORAGE)
        self.write(controller("endpoints"), "I", STATE)
        self.write(DEVICE + field("UsbDevice.buffer"), "I", WORK)
        self.write(STORAGE + field("MassStorage.buffer"), "I", SECTORS)
        self.write(HANDLE, "III", 1, 0, OPS)
        self.write(OPS + field("device_operations.read"), "5I", READ, WRITE, 0, CONTROL, CLOSE)
        self.hook("dev_open", self.open_media)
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
