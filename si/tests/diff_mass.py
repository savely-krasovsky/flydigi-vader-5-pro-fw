"""Bulk-only USB setup, buffer lifetime and media notification."""

from itertools import product

from board import CONTROLLER
from diff_endpoint import DATA, STATE, Endpoint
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

    for kind, command, length in product((1, 0x21, 0xa1, 0xc1), (0, 1, 10, 11, 254, 255), (0, 1, 64)):
        for cpu in pair.both:
            cpu.write(REQUEST, "BBHHH", kind, command, 0, 0, length)
            cpu.write(DEVICE+1, "B", 3)
        pair.call("mass_setup", 0x1E00D74, DEVICE, REQUEST, result=True)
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
