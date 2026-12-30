"""USB controller accesses, EP0 commands and reset notification order."""

import random
from itertools import product

from addresses import at, field, size
from baseband import register_value
from board import controller
from machine import require
from memory import BASE
from pointers import RAM_SIZE
from test_diff_memory import MemoryPair
from usb import CONTROL, DEVICE, IO, WORK, Usb


class UsbPair(MemoryPair):
    def __init__(self, elf, app, windows=(), model=Usb):
        windows = ((WORK, size("UsbWorkspace")), (controller("usb"), 4), *windows)
        super().__init__(elf, app, windows, model)

    def call_port(self, name, *args, result=False, budget=5000):
        # The SDK takes the port explicitly. The factory image selects USB0.
        expected = self.factory.call(name, *args, budget=budget)
        # Both HID reports and mass storage transmit on EP1.
        prefix = (0, 1) if name == "usb_g_ep_write" else (0,)
        actual = self.rebuilt.call(name, *prefix, *args, budget=budget)
        if result:
            require(actual == expected, f"{name}{args}: {actual} != {expected}")
        self.check(name)
        return expected

    def open_endpoint(self, address, kind, interrupts, buffer):
        # The factory image specializes the SDK call to USB0 and 64-byte packets.
        self.factory.call("usb_open_endpoint", address, kind, interrupts, buffer)
        rc = self.rebuilt.call("usb_g_ep_config", 0, address, kind, interrupts, buffer, 64)
        require(rc == 0, "USB endpoint configuration")
        self.check("usb_g_ep_config")

    def check(self, name):
        super().check(name)
        a, b = self.both
        require(a.usb == b.usb and a.transfers == b.transfers, f"{name}: USB registers")
        require(a.events == b.events, f"{name}: callbacks")
        io = [(reg, width, write, register_value(b, reg, value))
              for reg, width, write, value in b.io]
        require(a.io == io, f"{name}: USB MMIO access order")
        require(a.p33.regs == b.p33.regs, f"{name}: P33 registers")
        for device in self.both:
            device.transfers.clear()
            device.io.clear()


class UsbCallbacks(UsbPair):
    """Check each USB callback against its linked symbol before comparing RAM."""

    callbacks = {at(name): name for name in (
        "hid_receive", "hid_configure", "mass_configure", "hid_setup", "hid_reset",
        "hid_aux_setup", "hid_set_report", "mass_setup", "mass_reset", "mass_receive",
        "usb_standard")}

    def check(self, name):
        # Keep each binding after unbind. The test allocator can still expose
        # the old workspace even when the port has released its pointer.
        workspace, = self.factory.read(controller("usb"), "I")
        for address in (workspace + field("UsbWorkspace.device.setup"),
                        workspace + field("UsbWorkspace.device.receive"),
                        controller("hid_control.setup"), controller("hid_control.receive"),
                        *range(workspace + field("UsbWorkspace.handlers"),
                               workspace + size("UsbWorkspace"), 4),
                        *range(controller("usb_tx_done"), controller("flash_device"), 4)):
            # The live workspace can be a virtual heap allocation. Check
            # callbacks in its virtual snapshot and its physical pages.
            mapped = BASE <= address < BASE + RAM_SIZE
            if mapped or any(start <= address <= start + length - 4
                             for start, length in self.windows):
                pc, = self.factory.read(address, "I")
                if pc in self.callbacks:
                    self.bind_pointer(address, self.callbacks[pc])
                    if mapped:
                        self.bind_pointer(self.factory.physical(address), self.callbacks[pc])
        super().check(name)


def test_usb(elf, app):
    pair = UsbPair(elf, app)
    rng = random.Random(0x1E0015A)
    # LTO specializes the internal musb_write_* calls to USB0 in both images.
    for enabled in (False, True):
        for device in pair.both:
            device.regs[CONTROL] = 5 if enabled else 0
        for reg in range(32):
            word = rng.getrandbits(32)
            pair.call("musb_write_usb", reg, word)
            pair.call_port("musb_read_usb", reg, result=True)
        for endpoint in range(5):
            pair.call("musb_write_index", endpoint)
            pair.call("musb_write_usb", 20, 0xF1 + 2 * endpoint)
            pair.call("musb_write_usb", 21, 128 + endpoint)
            pair.call("musb_write_usb", 22, 1)
            pair.call("musb_write_usb", 23, 0)
        for endpoint in reversed(range(5)):
            count = pair.call_port("usb_g_ep_read", endpoint, 0, 1, 0, result=True)
            require(count == int(enabled), "Discard a byte from the selected endpoint")
        for command in range(0, 256, 17):
            pair.call_port("usb_write_csr0", command)
            pair.call_port("usb_read_csr0", result=True)
        for cmd in ("usb_ep0_RxPktEnd", "usb_ep0_ClrRxPktRdy", "usb_ep0_Set_Stall",
                    "usb_ep0_TxPktEnd"):
            pair.call_port(cmd)
    for delay in (17, 20000, 20001):
        for device in pair.both:
            device.delay = delay
        pair.call("musb_write_usb", 0, delay, budget=150000)
        for device in pair.both:
            device.delay = delay
        pair.call_port("musb_read_usb", 0, result=True, budget=150000)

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
            device.write(WORK + field("UsbWorkspace.reset"), "5I", *(
                pc if mask >> i & 1 else 0 for i, pc in enumerate(callbacks)))
        pair.call("usb_bus_reset", DEVICE)
        pair.call("usb_suspend")
        pair.call("usb_resume")
    return pair.results()


def test_control(elf, app):
    # test_diff_endpoint imports UsbPair from here.
    from test_diff_endpoint import BUFFER, COUNT, DATA, STATE, TX, Endpoint

    pair = UsbPair(elf, app, ((WORK + size("UsbWorkspace"), 4), (controller("endpoints"), 4),
                              (STATE, 128), (BUFFER, 64), (DATA, 512)), Endpoint)
    # The callbacks are only stored, so the same two words serve both images.
    for workspace in (0, WORK):
        for cpu in pair.both:
            cpu.write(controller("usb"), "I", workspace)
        for index in (*range(7), 0xffffffff):
            for name, pc in (("usb_register_setup", 0x1E0038C), ("usb_register_reset", 0x1E003B2)):
                pair.call(name, index, pc + index % 8 * 2, result=True)
    for cpu in pair.both:
        cpu.store(DATA, bytes(range(256)) * 2)
        cpu.write(STATE, "I", BUFFER)
        cpu.write(DEVICE + field("UsbDevice.buffer"), "I", WORK)
    sizes = (0, 1, 63, 64, 65, 128, 203, 512)
    for present, source, requested, length in product((0, STATE), (DATA, WORK),
                                                      (*sizes, 65535, 65537), sizes):
        for cpu in pair.both:
            cpu.write(controller("endpoints"), "I", present)
            cpu.store(WORK, bytes([0x5a]) * 512)
            cpu.usb[0, TX] = 2
        # The compiler passes the promoted SETUP wLength as the second argument.
        pair.call("usb_stage", DEVICE, requested, source, length, result=True)
        pair.call("usb_control_tx", DEVICE)
        total = min(requested & 65535, length)
        left, = pair.factory.read(DEVICE + field("UsbDevice.remaining"), "H")
        require(left == total, "EP0 busy")
        for offset in range(0, total+64, 64):
            for cpu in pair.both:
                cpu.usb[0, TX] = 0
            pair.call("usb_control_tx", DEVICE)
            if present and offset < total:
                require(pair.factory.regs[COUNT] == min(64, total-offset), "EP0 DMA length")
            if not pair.factory.read(DEVICE + field("UsbDevice.phase"), "B")[0]:
                break
        require(not pair.factory.read(DEVICE + field("UsbDevice.phase"), "B")[0],
                "EP0 transfer did not finish")
    return pair.results()
