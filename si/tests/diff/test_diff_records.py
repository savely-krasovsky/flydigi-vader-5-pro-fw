"""Exercise independent stored calibration, color and fallback decisions."""

import itertools
import random

from addresses import field, size
from board import CONTROLLER, controller
from machine import require
from records import COLORS, FACTORY, USER, PartialRecords, Records
from test_diff_memory import MemoryPair

MARKER = field("SwitchFactory.horizontal")
PALETTE = field("SwitchFactory.colors")
PAGE = size("SwitchFactory")


def test_records(elf, app):
    pair = MemoryPair(elf, app, ((CONTROLLER, field("Controller.vm")),), Records)
    rng = random.Random(0x1E02FE6)
    for signature, low, high in itertools.product((0, 0x35, 0xFF), (0, 0x50), (0, 0xFD)):
        for _ in range(4):
            colors = bytes([signature]) + rng.randbytes(15)
            factory = bytearray(rng.randbytes(PAGE))
            factory[MARKER:MARKER+2] = bytes([low, high])
            state = rng.randbytes(field("Controller.vm"))
            for device in pair.both:
                device.records.update({125: colors, 122: bytes(factory)})
                device.store(CONTROLLER, state)
            pair.call("switch_load_calibration")
            for device in pair.both:
                require(device.events == [("read", 125, 16), ("read", 122, PAGE)], "Read order")
                palette = colors[1:14] if signature == 0x35 else b"222" + b"\xff" * 10
                require(device.load(COLORS, 13) == palette, "Color override")
                require(device.load(controller("switch_factory.colors"), 13) == palette,
                        "Color override in the factory page")
                require(device.load(USER, 16) == b"\xff" * 16, "Erased prefix")
                if low or high:
                    factory[PALETTE:PALETTE+13] = palette
                    require(device.load(FACTORY, PAGE) == factory, "Partial marker was rejected")
    return pair.results()


def test_short_reads(elf, app):
    """Exercise each possible prefix of the palette and calibration page."""
    pair = MemoryPair(elf, app, ((CONTROLLER, field("Controller.vm")),), PartialRecords)
    rng = random.Random(125)
    colors = b"\x35" + rng.randbytes(15)
    # Both records are complete here. The reads show where the buffers are.
    for cpu in pair.both:
        cpu.records.update({125: colors, 122: bytes(PAGE)})
    pair.call("switch_load_calibration")
    buffers = []
    for cpu in pair.both:
        (palette_key, buffer, count), page = cpu.events
        require((palette_key, count) == (125, 16) and page == (122, cpu.at(FACTORY), PAGE),
                "Calibration read buffers")
        buffers.append(buffer)
    factory = bytearray(rng.randbytes(PAGE))
    factory[MARKER:MARKER+2] = b"\x50\xfd"
    for palette_length, page_length in itertools.product(range(17), range(PAGE + 1)):
        # Missing color bytes come from the stack. The factory page is
        # read directly into controller RAM and retains its previous tail.
        stack = bytes([0x35 if page_length % 2 else 0]) + rng.randbytes(15)
        previous = bytearray(rng.randbytes(PAGE))
        previous[MARKER:MARKER+2] = b"\0\0"
        for cpu, buffer in zip(pair.both, buffers, strict=True):
            cpu.store(buffer, stack)
            cpu.store(FACTORY, previous)
            cpu.records.update({125: colors[:palette_length], 122: factory[:page_length]})
        pair.call("switch_load_calibration")
        source = colors[:palette_length] + stack[palette_length:]
        palette = source[1:14] if source[0] == 0x35 else b"222" + b"\xff" * 10
        for cpu, buffer in zip(pair.both, buffers, strict=True):
            require(cpu.events == [(125, buffer, 16), (122, cpu.at(FACTORY), PAGE)],
                    "Calibration read buffers")
            require(cpu.load(COLORS, 13) == palette, "Partial palette selection")
            require(cpu.load(controller("switch_factory.colors"), 13) == palette,
                    "Partial palette in the factory page")
            if page_length > MARKER:
                expected = factory[:page_length] + previous[page_length:]
                expected[PALETTE:PALETTE+13] = palette
                require(cpu.load(FACTORY, PAGE) == expected, "Short factory page")
            else:
                require(cpu.read(controller("switch_factory.horizontal"), "H") == (0xFD50,),
                        "Factory fallback")
    return pair.results()
