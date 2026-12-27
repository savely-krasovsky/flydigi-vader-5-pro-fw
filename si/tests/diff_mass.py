"""Bulk-only USB setup, buffer lifetime and media notification."""

from itertools import product

from board import CONTROLLER
from diff_endpoint import DATA, STATE, TX, Endpoint
from diff_setup import INDEX, REQUEST
from diff_usb import UsbCallbacks
from machine import require
from usb import DEVICE, WORK

NOTIFY = 0x1DF0020
MASS = CONTROLLER+228


def compare(elf, app):
    def create():
        pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (STATE, 1024), (0x4fb8, 12),
                                        (0x117a8, 8), (0x2cc00, 0x3380)), Endpoint)
        for cpu in pair.both:
            cpu.start_stacks()
            cpu.write(CONTROLLER+384, "I", STATE)
            cpu.write(DEVICE+4, "I", WORK)
            cpu.hook(NOTIFY, lambda device, *_, c=cpu: c.events.append(("bulk", device)))
        return pair

    pair = create()
    for context in (False, True):
        if context:
            for _ in range(2):
                pair.call("mass_start", 0x1E01886, result=True, budget=30000)
            ptr, = pair.factory.read(MASS, "I")
            require(ptr and pair.factory.read(ptr+60, "I")[0], "Sector buffer missing")
            pair.windows += ((ptr, 64),)
        for handler in (0, NOTIFY, 0):
            pair.call("mass_notify", 0x1E01B96, handler, result=True)
            pair.call("mass_receive", 0x1E00E20, DEVICE, 1)
            expected = [("bulk", DEVICE)] if context and handler else []
            require(pair.factory.events == expected, "Receive callback")
    for interface in range(5):
        for cpu in pair.both:
            cpu.write(INDEX, "I", interface)
        pair.call("mass_configure", 0x1E00B18, 0, DATA, INDEX, result=True)
        pair.call("mass_reset", 0x1E00E14, DEVICE, interface)

    for kind, command, length in product((1, 0x21, 0xa1, 0xc1), (0, 1, 10, 11, 254, 255),
                                         (0, 1, 64, 65535)):
        for cpu in pair.both:
            cpu.write(REQUEST, "BBHHH", kind, command, 0, 0, length)
            cpu.write(DEVICE+1, "B", 3)
        pair.call("mass_setup", 0x1E00D74, DEVICE, REQUEST, result=True)
        if kind in (0x21, 0xa1) and command == 254:
            require(pair.factory.read(STATE + 8, "I") == (0x119f8,), "EP1 transmit DMA")
            require(pair.factory.read(STATE + 40, "I") == (0x11a80,), "EP1 receive DMA")
            require(pair.factory.read(STATE + 56, "I") == (0x11a80,), "First bulk OUT bank")
            require(pair.factory.read(DEVICE + 2, "H") == (min(1, length),), "LUN reply length")
    require(pair.factory.read(CONTROLLER+864, "I") == (0x1E00E20,), "Bulk OUT installation")
    pair.windows = pair.windows[:-1]
    for _ in range(2):
        pair.call("mass_stop", 0x1E01836, result=True, budget=30000)
    require(pair.factory.read(MASS, "I") == (0,), "Storage context release")
    counts, coverage = pair.results()

    for symbol, address in (("heap_zero", 0x1E2E520), ("malloc", 0x1E2E53E)):
        pair = create()
        for cpu in pair.both:
            cpu.hook(cpu.symbols.get(symbol, address), lambda *_: 0)
        pair.call("mass_start", 0x1E01886, result=True, budget=30000)
        require(bool(pair.factory.read(MASS, "I")[0]) == (symbol == "malloc"),
                "Partial allocation lifetime")
        pair.call("mass_stop", 0x1E01836, result=True, budget=30000)
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)
    return counts, coverage


def compare_media(elf, app):
    from diff_device import HANDLE
    from kernel import SCHEDULER_WINDOWS
    from media import MASS_LOCK, NAME, STORAGE, Media

    pair = UsbCallbacks(elf, app, ((CONTROLLER, 6712), (STORAGE, 64), (HANDLE, 128),
                                    (STATE, 256), (0x119f8, 272), *SCHEDULER_WINDOWS), Media)
    pair.call("mutex_create", 0x21C2, MASS_LOCK)
    for context, present in product((0, STORAGE), (False, True)):
        for cpu in pair.both:
            cpu.write(MASS, "I", context)
            cpu.store(NAME, b"sd0\0")
            cpu.present = present
        for _ in range(2):
            pair.call("mass_open_media", 0x1E01C2C, NAME)
        for _ in range(2):
            pair.call("mass_close_media", 0x1E01BAC)

    for online, ejected, mounted, handle in product((0, 1), (0, 1), (0, HANDLE), (0, HANDLE)):
        for cpu in pair.both:
            cpu.online = online
            cpu.write(STORAGE+48, "B", ejected)
            cpu.write(STORAGE+52, "I", mounted)
        pair.call("mass_ready", 0x1E00F08, handle, result=True)
    for sector, count in product((0, 1, 0xfffe, 0xffff, 0x10001), range(5)):
        for cpu in pair.both:
            cpu.write(NAME, "I", sector)
        pair.call("mass_read_be32", 0x1E00F4C, NAME, result=True)
        pair.call("mass_stage", 0x1E00FA8, sector, count, NAME)

    for cpu in pair.both:
        cpu.write(REQUEST, "BBHHH", 0xa1, 254, 0, 0, 1)
        cpu.store(NAME, bytes(range(256)))
    pair.call("mass_setup", 0x1E00D74, DEVICE, REQUEST, result=True)
    for size in (0, 1, 31, 64, 65, 192):
        pair.call("mass_send", 0x1E00F06, NAME, size, result=True)
        require(pair.factory.packets == pair.rebuilt.packets, "USB mass storage packets")
    # LTO propagates the failure status directly to the CSW writers.
    # Observe the command itself through the EP1 transmit CSR.
    for delay in (0, 3):
        for cpu in pair.both:
            cpu.usb[1, TX] = 0x80
            cpu.usb[1, TX + 1] = 0xab
            cpu.delay = delay
        pair.call("mass_stall_tx", 0x1E00F40)
        require((pair.factory.usb[1, TX], pair.factory.usb[1, TX + 1]) == (0x10, 0),
                "EP1 IN stall")
    for direction, error in product((0, 1), (0, 2, 3, 15)):
        for cpu in pair.both:
            cpu.write(STORAGE+39, "I", 0x11223344)
        pair.call("mass_error", 0x1E00F62, direction, error)
    return pair.results()
