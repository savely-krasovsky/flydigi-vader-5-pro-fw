"""Bulk-only USB setup, buffer lifetime and media notification."""

from itertools import product

from addresses import at, field, size
from board import CONTROLLER, controller
from kernel import SCHEDULER_WINDOWS
from machine import require
from media import MASS_LOCK, NAME, STORAGE, Media
from test_diff_device import HANDLE
from test_diff_endpoint import DATA, STATE, TX, Endpoint
from test_diff_setup import INDEX, REQUEST
from test_diff_usb import UsbCallbacks
from usb import DEVICE, WORK

NOTIFY = 0x1DF0020
MASS = controller("mass")


def test_mass(elf, app):
    def create():
        pair = UsbCallbacks(elf, app, ((CONTROLLER, size("Controller")), (STATE, 1024),
                                        (at("heap_end"), 12), (at("free_list"), 8),
                                        (0x2cc00, 0x3380)), Endpoint)
        for cpu in pair.both:
            cpu.start_stacks()
            cpu.write(controller("endpoints"), "I", STATE)
            cpu.write(DEVICE + field("UsbDevice.buffer"), "I", WORK)
            cpu.hook(NOTIFY, lambda device, *_, c=cpu: c.events.append(("bulk", device)))
        return pair

    pair = create()
    for context in (False, True):
        if context:
            for _ in range(2):
                pair.call("mass_start", result=True, budget=30000)
            ptr, = pair.factory.read(MASS, "I")
            require(ptr and pair.factory.read(ptr + field("MassStorage.buffer"), "I")[0],
                    "Sector buffer missing")
            pair.windows += ((ptr, size("MassStorage")),)
        for handler in (0, NOTIFY, 0):
            pair.call("mass_notify", handler, result=True)
            pair.call("mass_receive", DEVICE, 1)
            expected = [("bulk", DEVICE)] if context and handler else []
            require(pair.factory.events == expected, "Receive callback")
    for interface in range(5):
        for cpu in pair.both:
            cpu.write(INDEX, "I", interface)
        pair.call("mass_configure", 0, DATA, INDEX, result=True)
        pair.call("mass_reset", DEVICE, interface)

    for kind, command, length in product((1, 0x21, 0xa1, 0xc1), (0, 1, 10, 11, 254, 255),
                                         (0, 1, 64, 65535)):
        for cpu in pair.both:
            cpu.write(REQUEST, "BBHHH", kind, command, 0, 0, length)
            cpu.write(DEVICE + field("UsbDevice.phase"), "B", 3)
        pair.call("mass_setup", DEVICE, REQUEST, result=True)
        if kind in (0x21, 0xa1) and command == 254:
            require(pair.factory.read(STATE + field("UsbEndpoints.tx"), "I") ==
                    (at("usb_bulk", "tx"),), "EP1 transmit DMA")
            require(pair.factory.read(STATE + field("UsbEndpoints.rx"), "I") ==
                    (at("usb_bulk", "rx"),), "EP1 receive DMA")
            require(pair.factory.read(STATE + field("UsbEndpoints.rx_bank"), "I") ==
                    (at("usb_bulk", "rx"),), "First bulk OUT bank")
            require(pair.factory.read(DEVICE + field("UsbDevice.remaining"), "H") ==
                    (min(1, length),), "LUN reply length")
    require(pair.factory.read(controller("usb_rx[1]"), "I") == (at("mass_receive"),),
            "Bulk OUT installation")
    pair.windows = pair.windows[:-1]
    for _ in range(2):
        pair.call("mass_stop", result=True, budget=30000)
    require(pair.factory.read(MASS, "I") == (0,), "Storage context release")
    counts, coverage = pair.results()

    for symbol in ("heap_zero", "malloc"):
        pair = create()
        for cpu in pair.both:
            cpu.hook(symbol, lambda *_: 0)
        pair.call("mass_start", result=True, budget=30000)
        require(bool(pair.factory.read(MASS, "I")[0]) == (symbol == "malloc"),
                "Partial allocation lifetime")
        pair.call("mass_stop", result=True, budget=30000)
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)
    return counts, coverage


def test_media(elf, app):
    pair = UsbCallbacks(elf, app, ((CONTROLLER, size("Controller")),
                                    (STORAGE, size("MassStorage")), (HANDLE, 128),
                                    (STATE, 256), (at("usb_bulk"), size("usb_bulk")),
                                    *SCHEDULER_WINDOWS), Media)
    pair.call("mutex_create", MASS_LOCK)
    for context, present in product((0, STORAGE), (False, True)):
        for cpu in pair.both:
            cpu.write(MASS, "I", context)
            cpu.store(NAME, b"sd0\0")
            cpu.present = present
        for _ in range(2):
            pair.call("mass_open_media", NAME)
        for _ in range(2):
            pair.call("mass_close_media")

    for online, ejected, mounted, handle in product((0, 1), (0, 1), (0, HANDLE), (0, HANDLE)):
        for cpu in pair.both:
            cpu.online = online
            cpu.write(STORAGE + field("MassStorage.ejected"), "B", ejected)
            cpu.write(STORAGE + field("MassStorage.media"), "I", mounted)
        pair.call("mass_ready", handle, result=True)
    for sector, count in product((0, 1, 0xfffe, 0xffff, 0x10001), range(5)):
        for cpu in pair.both:
            cpu.write(NAME, "I", sector)
        pair.call("mass_read_be32", NAME, result=True)
        pair.call("mass_stage", sector, count, NAME)

    for cpu in pair.both:
        cpu.write(REQUEST, "BBHHH", 0xa1, 254, 0, 0, 1)
        cpu.store(NAME, bytes(range(256)))
    pair.call("mass_setup", DEVICE, REQUEST, result=True)
    for length in (0, 1, 31, 64, 65, 192):
        pair.call("mass_send", NAME, length, result=True)
        require(pair.factory.packets == pair.rebuilt.packets, "USB mass storage packets")
    # LTO propagates the failure status directly to the CSW writers.
    # Observe the command itself through the EP1 transmit CSR.
    for delay in (0, 3):
        for cpu in pair.both:
            cpu.usb[1, TX] = 0x80
            cpu.usb[1, TX + 1] = 0xab
            cpu.delay = delay
        pair.call("mass_stall_tx")
        require((pair.factory.usb[1, TX], pair.factory.usb[1, TX + 1]) == (0x10, 0),
                "EP1 IN stall")
    for direction, error in product((0, 1), (0, 2, 3, 15)):
        for cpu in pair.both:
            cpu.write(STORAGE + field("MassStorage.reply.residue"), "I", 0x11223344)
        pair.call("mass_error", direction, error)
    return pair.results()
