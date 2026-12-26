"""Exercise independent stored calibration, color and fallback decisions."""

import itertools
import random

from board import CONTROLLER
from diff_memory import MemoryPair
from machine import require
from records import COLORS, FACTORY, USER, Records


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
