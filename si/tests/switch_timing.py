"""Deliver Switch USB and Main transfers on selected steps of a running input tick."""

import argparse
import os
from functools import partial
from struct import pack

from board import CONTROLLER, packet
from diff_input_loop import (SWITCH_LEFT, SWITCH_MOTION, SWITCH_RIGHT, SwitchPair,
                             TimedInputLoop, switch_feedback, usb_during_reply)
from machine import reference, require


MOTION_STEPS = (1469, 1477, 1485, 1491, 1497, 1505)
LEFT_CUTOFF, RIGHT_CUTOFF = 2220, 2208
# Clockwise from Up. Main mask, Switch left buttons and last current-tick OUT.
DIRECTIONS = (
    (1, 2, 2230), (3, 6, 2233), (2, 4, 2228), (6, 5, 2233),
    (4, 1, 2230), (12, 9, 2232), (8, 8, 2230), (9, 10, 2233),
)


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


def check_output(pair, right, last, offset, *, overlap=False, buttons=b"\x08\x80\x00"):
    initial = (0, 0)
    if right:
        # With the left motor running, the tick skips the override release.
        pair.send(SWITCH_LEFT)
        pair.tick(b"")
        check_motors(pair, initial, (204, 0))
        initial = (204, 0)

    command = (SWITCH_RIGHT if right else SWITCH_LEFT).ljust(64, b"\0")
    levels = (204, 204 if right else 0)
    when = last + offset
    pending = offset > 0
    for device in pair.both:
        require(device.read(CONTROLLER + 30, "B") == (20 if right else 0,), "Left timeout")
        stage = partial(device.stage_output, command)
        if overlap:
            reports = usb_during_reply(device, pair.request, switch_feedback(initial),
                                       stage, steps=when)
        else:
            reports, delay = device.usb_frame(when, stage)
            # The branch that selects USB and calls switch_send_standard
            # predicates four instructions. IRQ 9 waits until all four retire.
            require(delay == (12 - offset if 8 <= offset < 12 else 0), "USB interrupt delay")
        require(device.load(CONTROLLER + 2732, 64) == command, "Vibration request in first bank")
        require(device.read(CONTROLLER, "B") == (pending,), "HID bank consumption")
        if pending:
            standard(reports, buttons, SWITCH_MOTION * 3)
        else:
            require(not reports, "Vibration replaces the periodic IN report")

    current = initial if pending else levels
    check_motors(pair, initial, current)
    pair.check(f"Switch USB vibration at step {when}")
    pair.tick(b"" if pending else b"\x30")
    check_motors(pair, current, levels)
    pair.check("Switch feedback on next tick")


def check_direction(pair, hat, offset):
    # Keep A held and change only the four direction bits in Main's sample.
    direction, left, last = DIRECTIONS[hat]
    sample = bytearray(pair.request[4:28])
    sample[5] |= direction
    pair.request = packet(0x24, sample)
    for device in pair.both:
        require(device.transaction(pair.request) == switch_feedback((0, 0)), "D-pad exchange")
    check_output(pair, False, last, offset, buttons=bytes((8, 0x80, left)))
    for device in pair.both:
        require(device.read(CONTROLLER + 11, "B") == (hat,), "Switch hat direction")


def queue_second(pair, when, expected):
    # The worker clears the first bank with separate read, mask and write
    # instructions. An OUT between the read and write can lose its ready bit.
    pair.send(SWITCH_LEFT)
    command = SWITCH_RIGHT.ljust(64, b"\0")
    pending = expected[-1]
    for device in pair.both:
        writes = []
        access = device.cpu.access

        def observe(address, width, write, value):
            if address == CONTROLLER and write:
                require(width == 1, "HID ready byte")
                writes.append(value)
            return access(address, width, write, value)

        device.cpu.access = observe
        try:
            reports, delay = device.usb_frame(when, partial(device.stage_output, command))
        finally:
            device.cpu.access = access
        require(not reports and delay == 0, "Second request during first bank consumption")
        require(tuple(writes) == expected, f"HID ready writes at {when}: {writes}")
        bank = 0 if pending == 1 else 1
        require(device.load(CONTROLLER + 2732 + 64 * bank, 64) == command, "Second HID request")

    check_motors(pair, (0, 0), (204, 0))
    pair.check(f"Two Switch commands at step {when}")
    pair.tick(b"" if pending else b"\x30")
    check_motors(pair, (204, 0), (204, 204 if pending else 0))
    pair.check("Next Switch tick after concurrent bank release")


def compare(elf, app):
    # Observe each guest store to the HID mask, even outside make practical.
    os.environ["SI_RAM_ORDER"] = "1"

    def start():
        pair = SwitchPair(elf, app, model=TimedInputLoop)
        pair.start_standard()
        return pair

    samples = [step + delta for step in MOTION_STEPS for delta in (-1, 0, 1)]
    samples.extend(range(1619, 1623))
    for when in samples:
        check_sampling(start(), when)
    offsets = (*range(-3, 3), *range(7, 13))
    overlaps = 0
    for right, last in ((False, LEFT_CUTOFF), (True, RIGHT_CUTOFF)):
        for offset in offsets:
            check_output(start(), right, last, offset)
        for when in (MOTION_STEPS[0], last - 1, last, last + 1):
            check_output(start(), right, last, when - last, overlap=True)
            overlaps += 1
    for hat in range(len(DIRECTIONS)):
        for offset in (0, 1):
            check_direction(start(), hat, offset)
    queued = ((2233, (3, 2)), (2234, (3, 0)), (2235, (3, 0)), (2236, (0, 1)))
    for when, expected in queued:
        queue_second(start(), when, expected)
    print(f"Switch timing matched for {len(samples)} Main samples, {2 * len(offsets)} USB requests, "
          f"{2 * len(DIRECTIONS)} D-pad boundaries, {overlaps} simultaneous SPI and USB "
          f"transfers and {len(queued)} queued commands")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf")
    parser.add_argument("reference")
    args = parser.parse_args()
    compare(args.elf, reference(args.reference))
