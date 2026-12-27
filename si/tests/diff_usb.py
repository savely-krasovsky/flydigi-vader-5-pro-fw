"""USB controller accesses, EP0 commands and reset notification order."""

import random

from board import CONTROLLER
from diff_memory import MemoryPair
from machine import require
from memory import BASE
from ram_order import RAM_SIZE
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


class UsbCallbacks(UsbPair):
    """Check each USB callback against its linked symbol before comparing RAM."""

    callbacks = {
        0x1E0033E: "hid_receive", 0x1E003D2: "hid_configure", 0x1E00B18: "mass_configure",
        0x1E004EE: "hid_setup", 0x1E00788: "hid_reset", 0x1E007A2: "hid_aux_setup",
        0x1E00A12: "hid_set_report", 0x1E00D74: "mass_setup", 0x1E00E14: "mass_reset",
        0x1E00E20: "mass_receive", 0x1E01D6A: "usb_standard",
    }

    def check(self, name):
        # Keep each binding after unbind. The test allocator can still expose
        # the old workspace even when the port has released its pointer.
        workspace, = self.factory.read(CONTROLLER+412, "I")
        for address in (workspace+524, workspace+528, CONTROLLER+932, CONTROLLER+936,
                        *range(workspace+544, workspace+584, 4), *range(CONTROLLER+840, CONTROLLER+900, 4)):
            # The live workspace can be a virtual heap allocation. Check
            # callbacks in its virtual snapshot and its physical pages.
            mapped = BASE <= address < BASE + RAM_SIZE
            if mapped or any(start <= address <= start + size - 4 for start, size in self.windows):
                pc, = self.factory.read(address, "I")
                if pc in self.callbacks:
                    self.bind_pointer(address, pc, self.callbacks[pc])
                    if mapped:
                        self.bind_pointer(self.factory.physical(address), pc, self.callbacks[pc])
        super().check(name)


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
            pair.call("usb_rx_status", 0x1E001BE, endpoint, result=True)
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


def compare_control(elf, app):
    from itertools import product
    from diff_endpoint import BUFFER, COUNT, DATA, STATE, TX, Endpoint

    pair = UsbPair(elf, app, ((WORK+584, 4), (CONTROLLER+384, 4), (STATE, 128),
                              (BUFFER, 64), (DATA, 512)), Endpoint)
    for workspace in (0, WORK):
        for cpu in pair.both:
            cpu.write(CONTROLLER + 412, "I", workspace)
        for index in (*range(7), 0xffffffff):
            for name, pc in (("usb_register_setup", 0x1E0038C), ("usb_register_reset", 0x1E003B2)):
                pair.call(name, pc, index, pc + index % 8 * 2, result=True)
    for cpu in pair.both:
        cpu.store(DATA, bytes(range(256)) * 2)
        cpu.write(STATE, "I", BUFFER)
        cpu.write(DEVICE+4, "I", WORK)
    sizes = (0, 1, 63, 64, 65, 128, 203, 512)
    for present, source, requested, length in product((0, STATE), (DATA, WORK), (*sizes, 65535, 65537), sizes):
        for cpu in pair.both:
            cpu.write(CONTROLLER+384, "I", present)
            cpu.store(WORK, bytes([0x5a]) * 512)
            cpu.usb[0, TX] = 2
        # LTO passes the promoted SETUP wLength as the second argument.
        pair.call("usb_stage", 0x1E00460, DEVICE, requested, source, length, result=True)
        pair.call("usb_control_tx", 0x1E020B8, DEVICE)
        total = min(requested & 65535, length)
        left, = pair.factory.read(DEVICE+2, "H")
        require(left == total, "EP0 busy")
        for offset in range(0, total+64, 64):
            for cpu in pair.both:
                cpu.usb[0, TX] = 0
            pair.call("usb_control_tx", 0x1E020B8, DEVICE)
            if present and offset < total:
                require(pair.factory.regs[COUNT] == min(64, total-offset), "EP0 DMA length")
            if not pair.factory.read(DEVICE+1, "B")[0]:
                break
        require(not pair.factory.read(DEVICE+1, "B")[0], "EP0 transfer did not finish")
    return pair.results()
