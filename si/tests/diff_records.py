"""Exercise independent stored calibration, color and fallback decisions."""

import itertools
import random

from board import CONTROLLER
from diff_memory import MemoryPair
from machine import require
from records import COLORS, FACTORY, USER, PartialRecords, Records


def compare(elf, app):
    pair = MemoryPair(elf, app, ((CONTROLLER, 5000),), Records)
    rng = random.Random(0x1E02FE6)
    for signature, low, high in itertools.product((0, 0x35, 0xFF), (0, 0x50), (0, 0xFD)):
        for _ in range(4):
            colors = bytes([signature]) + rng.randbytes(15)
            factory = bytearray(rng.randbytes(192))
            factory[128:130] = bytes([low, high])
            state = rng.randbytes(5000)
            for device in pair.both:
                device.records.update({125: colors, 122: bytes(factory)})
                device.store(CONTROLLER, state)
            pair.call("switch_load_calibration", 0x1E02FE6)
            for device in pair.both:
                require(device.events == [("read", 125, 16), ("read", 122, 192)], "Read order")
                palette = colors[1:14] if signature == 0x35 else b"222" + b"\xff" * 10
                require(device.load(COLORS, 13) == device.load(FACTORY + 80, 13) == palette,
                        "Color override")
                require(device.load(USER, 16) == b"\xff" * 16, "Erased prefix")
                if low or high:
                    factory[80:93] = palette
                    require(device.load(FACTORY, 192) == factory, "Partial marker was rejected")
    return pair.results()


def compare_short_reads(elf, app):
    """Exercise each possible prefix of the palette and calibration page."""
    pair = MemoryPair(elf, app, ((CONTROLLER, 5000),), PartialRecords)
    rng = random.Random(125)
    colors = b"\x35" + rng.randbytes(15)
    factory = bytearray(rng.randbytes(192))
    factory[128:130] = b"\x50\xfd"
    for palette_length, page_length in itertools.product(range(17), range(193)):
        # Missing color bytes come from the stack. The factory page is
        # read directly into controller RAM and retains its previous tail.
        stack = bytes([0x35 if page_length % 2 else 0]) + rng.randbytes(15)
        previous = bytearray(rng.randbytes(192))
        previous[128:130] = b"\0\0"
        for cpu in pair.both:
            cpu.store(cpu.call_stack - 48, stack)
            cpu.store(FACTORY, previous)
            cpu.records.update({125: colors[:palette_length], 122: factory[:page_length]})
        pair.call("switch_load_calibration", 0x1E02FE6)
        source = colors[:palette_length] + stack[palette_length:]
        palette = source[1:14] if source[0] == 0x35 else b"222" + b"\xff" * 10
        for cpu in pair.both:
            require(cpu.events == [(125, cpu.call_stack - 48, 16), (122, FACTORY, 192)],
                    "Calibration read buffers")
            require(cpu.load(COLORS, 13) == cpu.load(FACTORY + 80, 13) == palette,
                    "Partial palette selection")
            if page_length > 128:
                expected = factory[:page_length] + previous[page_length:]
                expected[80:93] = palette
                require(cpu.load(FACTORY, 192) == expected, "Short factory page")
            else:
                require(cpu.read(FACTORY + 128, "H") == (0xFD50,), "Factory fallback")
    return pair.results()
