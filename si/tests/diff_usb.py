"""USB controller accesses, EP0 commands and reset notification order."""

import random

from board import CONTROLLER
from diff_memory import MemoryPair
from machine import require
from usb import CONTROL, DEVICE, IO, WORK, Usb


class UsbPair(MemoryPair):
    def __init__(self, elf, app, windows=(), model=Usb):
        super().__init__(elf, app, ((WORK, 584), (CONTROLLER + 412, 4), *windows), model)

    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.usb == b.usb and a.transfers == b.transfers, f"{name}: USB registers")
        require(a.events == b.events, f"{name}: callbacks")
        require(a.io == b.io, f"{name}: USB MMIO access order")
        require(a.p33.regs == b.p33.regs, f"{name}: P33 registers")
        for device in self.both:
            device.transfers.clear()
            device.io.clear()


def compare(elf, app):
    pair = UsbPair(elf, app)
    rng = random.Random(0x1E0015A)
    for enabled in (False, True):
        for device in pair.both:
            device.regs[CONTROL] = 5 if enabled else 0
        for reg in range(32):
            word = rng.getrandbits(32)
            pair.call("usb_write", 0x1E0015A, reg, word)
            pair.call("usb_read", 0x1E0018A, reg, result=True)
        for endpoint in range(5):
            pair.call("usb_select", 0x1E00184, endpoint)
            pair.call("usb_write", 0x1E0015A, 20, 250 + endpoint)
            pair.call("usb_write", 0x1E0015A, 21, 128 + endpoint)
        for endpoint in reversed(range(5)):
            pair.call("usb_rx_count", 0x1E001BE, endpoint, result=True)
        for command in range(0, 256, 17):
            pair.call("usb_control_write", 0x1E0208A, command)
            pair.call("usb_control_status", 0x1E0206C, result=True)
        for i, cmd in enumerate(("usb_ack_status", "usb_ack_data", "usb_stall", "usb_send_status")):
            pair.call(cmd, 0x1E020A8 + 4 * i)
    for delay in (17, 20000, 20001):
        for device in pair.both:
            device.delay = delay
        pair.call("usb_write", 0x1E0015A, 0, delay, budget=150000)
        for device in pair.both:
            device.delay = delay
        pair.call("usb_read", 0x1E0018A, 0, result=True, budget=150000)

    callbacks = [0x1DF0100 + i * 2 for i in range(5)]
    for device in pair.both:
        for slot in callbacks:
            device.hook(slot, lambda arg, itf, *_, n=slot, d=device: d.events.append((n, arg, itf)))
    for mask in range(32):
        io = rng.getrandbits(16)
        for device in pair.both:
            device.regs[IO] = io
            device.regs[CONTROL] = 5
            device.write(DEVICE, "B", mask + 32)
            device.write(WORK + 564, "5I", *(pc if mask >> i & 1 else 0
                                              for i, pc in enumerate(callbacks)))
        pair.call("usb_bus_reset", 0x1E01FAE, DEVICE)
        pair.call("usb_suspend", 0x1E0203E)
        pair.call("usb_resume", 0x1E02006)
    return pair.results()
