"""Check both channels, including the overlap of hold, timeout and quiet periods."""

import itertools
import random

from board import CONTROLLER, packet
from diff_kernel import KernelPair
from machine import require
from rumble import Feedback, LATCHES, PROFILE, RUMBLE


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 600),), Feedback)
    rng = random.Random(0x1E051FC)
    for profile, side, held, active in itertools.product((0, 1, 96, 144, 184, 224, 255),
                                                         (0, 1, 2), (0, 1), (0, 1)):
        for amplitude in (0, 1, 100, 127, 128, 254, 255, 0xFFFFFFFF):
            for device in pair.both:
                device.write(PROFILE, "B", profile)
                device.write(RUMBLE + bool(side), "B", held)
                device.write(LATCHES + 4 * bool(side), "B", active)
            pair.call("rumble_level", 0x1E051FC, side, amplitude, result=True)

    def tick():
        for device in pair.both:
            device.advance()
        pair.check("rumble_tick")

    for _ in range(256):
        state = rng.randbytes(600)
        for device in pair.both:
            device.store(CONTROLLER, state)
        tick()

    for profile in (0, 96, 144, 184, 224, 255):
        for device in pair.both:
            device.store(CONTROLLER, bytes(600))
            device.write(PROFILE, "B", profile)
            device.write(CONTROLLER + 92, "B", 18)
        for left, right in ((0, 0), (128, 33), (0, 70), (45, 0), (255, 255), (0, 0)):
            pair.call("rumble_update", 0x1E0535C, left, right, result=True)
            for _ in range(15):
                tick()
                a, b = [dev.transfer(packet(0x24)) for dev in pair.both]
                require(a == b, "Feedback over SPI")
        pair.call("rumble_override", 0x1E0540E, 184, result=True)
        for _ in range(106):
            tick()
        pair.call("rumble_override", 0x1E0540E, 0, result=True)
    return pair.results()
