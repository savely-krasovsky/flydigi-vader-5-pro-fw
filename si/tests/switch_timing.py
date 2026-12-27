"""Deliver Switch USB and Main transfers on selected steps of a running input tick."""

import argparse
from struct import pack

from board import CONTROLLER, packet
from diff_input_loop import (SWITCH_LEFT, SWITCH_MOTION, SWITCH_RIGHT, SwitchPair,
                             TimedInputLoop, switch_feedback)
from machine import reference, require


def standard(reports, buttons, history):
    require(len(reports) == 1 and len(reports[0]) == 64 and reports[0][0] == 0x30,
            "Expected one standard Switch report")
    require(reports[0][3:6] == buttons, "Switch buttons")
    require(reports[0][13:49] == history, "Switch motion history")


def check_sampling(pair, when):
    # Replace A with B and LB. Main sends the gyro before the accelerometer.
    # The Switch report orders them the other way round and negates both Ys.
    request = packet(0x24, pack("<5BIB6hBB", 75, 132, 120, 134, 108, (1 << 5) | (1 << 10), 0,
                                -257, 514, 771, 1028, -1285, 1542, 96, 43))
    motion = pack("<6h", 1028, 1285, 1542, -257, -514, 771)
    split = 2 * sum(when > step for step in MOTION_STEPS)
    history = SWITCH_MOTION * 2 + SWITCH_MOTION[:split] + motion[split:]
    # The task reads the second byte of Main's mask one step before the first.
    buttons = bytes((4 if when <= 1621 else 8, 0x80, 0x40 if when <= 1620 else 0))
    for device in pair.both:
        reports, reply = device.spi_frame(request, when)
        require(reply == switch_feedback((0, 0)), "Switch reply during DMA")
        standard(reports, buttons, history)
    pair.check(f"Main SPI completion at step {when}")
    for device in pair.both:
        standard(device.frame(), b"\x04\x80\x40", history[12:] + motion)
    pair.check("Updated controls on next Switch tick")


def check_motors(pair, previous, levels):
    for device in pair.both:
        require(device.read(CONTROLLER + 58, "BB") == levels, "Switch kick levels")
        require(device.transaction() == switch_feedback(previous), "Cached SPI response")
        require(device.transaction(pair.request) == switch_feedback(levels), "Published levels")


def check_output(pair, right, offset):
    initial = (0, 0)
    if right:
        # With the left motor running, the tick skips the override release.
        pair.send(SWITCH_LEFT)
        pair.tick(b"")
        check_motors(pair, initial, (204, 0))
        initial = (204, 0)

    command = (SWITCH_RIGHT if right else SWITCH_LEFT).ljust(64, b"\0")
    levels = (204, 204 if right else 0)
    when = (2208 if right else 2220) + offset
    pending = offset > 0
    for device in pair.both:
        require(device.read(CONTROLLER + 30, "B") == (20 if right else 0,), "Left timeout")
        reports, delay = device.usb_frame(when, lambda: device.stage_output(command))
        # The branch that selects USB and calls switch_send_standard
        # predicates four instructions. IRQ 9 waits until all four retire.
        require(delay == (12 - offset if 8 <= offset < 12 else 0), "USB interrupt delay")
        require(device.load(CONTROLLER + 2732, 64) == command, "Vibration request in first bank")
        require(device.read(CONTROLLER, "B") == (pending,), "HID bank consumption")
        if pending:
            standard(reports, b"\x08\x80\x00", SWITCH_MOTION * 3)
        else:
            require(not reports, "Vibration replaces the periodic IN report")

    current = initial if pending else levels
    check_motors(pair, initial, current)
    pair.check(f"Switch USB vibration at step {when}")
    pair.tick(b"" if pending else b"\x30")
    check_motors(pair, current, levels)
    pair.check("Switch feedback on next tick")


MOTION_STEPS = (1469, 1477, 1485, 1491, 1497, 1505)


def compare(elf, app):
    def start():
        pair = SwitchPair(elf, app, model=TimedInputLoop)
        pair.start_standard()
        return pair

    samples = [step + delta for step in MOTION_STEPS for delta in (-1, 0, 1)]
    samples.extend(range(1619, 1623))
    for when in samples:
        check_sampling(start(), when)
    offsets = (*range(-3, 3), *range(7, 13))
    for right in (False, True):
        for offset in offsets:
            check_output(start(), right, offset)
    print(f"Switch timing matched for {len(samples)} Main samples and {2 * len(offsets)} USB requests")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    parser.add_argument("reference")
    args = parser.parse_args()
    compare(args.elf, reference(args.reference))
