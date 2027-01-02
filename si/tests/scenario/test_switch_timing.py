"""Deliver Switch USB and Main transfers on selected steps of a running input tick."""

from functools import partial
from itertools import product
from struct import pack

import pytest

from board import controller, packet
from boundary import last_steps
from machine import require
from test_diff_input_loop import (SWITCH_LEFT, SWITCH_MOTION, SWITCH_RIGHT, SwitchPair,
                                  TimedInputLoop, switch_feedback, usb_during_reply)

# Steps of a tick that contain the sampling of Main's data and of the HID output.
SAMPLING, OUTPUT = (1300, 1900), (1800, 2600)
# Clockwise from Up. Main mask and Switch left buttons.
DIRECTIONS = ((1, 2), (3, 6), (2, 4), (6, 5), (4, 1), (12, 9), (8, 8), (9, 10))


def standard(reports, buttons, history):
    require(len(reports) == 1 and len(reports[0]) == 64 and reports[0][0] == 0x30,
            "Expected one standard Switch report")
    require(reports[0][3:6] == buttons, "Switch buttons")
    require(reports[0][13:49] == history, "Switch motion history")


# Replace A with B and LB. Main sends the gyro before the accelerometer.
# The Switch report orders them the other way round and negates both Ys.
REPLACED = packet(0x24, pack("<5BIB6hBB", 75, 132, 120, 134, 108, (1 << 5) | (1 << 10), 0,
                             -257, 514, 771, 1028, -1285, 1542, 96, 43))
MOTION = pack("<6h", 1028, 1285, 1542, -257, -514, 771)
OLD_BUTTONS, NEW_BUTTONS = b"\x08\x80\x00", b"\x04\x80\x40"


def sampled(report):
    """Which of the six motion words and two button bytes are from the new sample."""
    latest = report[37:49]
    motion = tuple(latest[i:i+2] == MOTION[i:i+2] for i in range(0, 12, 2))
    return *motion, report[3] == NEW_BUTTONS[0], report[5] == NEW_BUTTONS[2]


def sample_at(pair, whens):
    reports = []
    for device, when in zip(pair.both, whens):
        (report,), reply = device.spi_frame(REPLACED, when)
        require(reply == switch_feedback((0, 0)), "Switch reply during DMA")
        reports.append(report)
    return reports


def check_sampling(pair, whens, value, early):
    reports = sample_at(pair, whens)
    for report in reports:
        new = sampled(report)
        require(new[value] == early, f"Value {value} at steps {whens}")
        # Each value is old or new as a whole.
        motion = b"".join((MOTION if fresh else SWITCH_MOTION)[2*i:2*i+2]
                          for i, fresh in enumerate(new[:6]))
        buttons = bytes((NEW_BUTTONS[0] if new[6] else OLD_BUTTONS[0], 0x80,
                         NEW_BUTTONS[2] if new[7] else OLD_BUTTONS[2]))
        standard([report], buttons, SWITCH_MOTION * 2 + motion)
    for device, report in zip(pair.both, reports):
        standard(device.frame(), NEW_BUTTONS, report[25:49] + MOTION)


def check_motors(pair, previous, levels):
    for device in pair.both:
        require(device.read(controller("motors"), "BB") == levels, "Switch kick levels")
        require(device.transaction() == switch_feedback(previous), "Cached SPI response")
        require(device.transaction(pair.request) == switch_feedback(levels), "Published levels")


def consumed(pair, whens, command):
    """Whether the tick still takes a command that arrives at these steps."""
    results = []
    for device, when in zip(pair.both, whens):
        device.usb_frame(when, partial(device.stage_output, command.ljust(64, b"\0")))
        results.append(device.read(controller("hid_ready_mask"), "B") == (0,))
    return results


def check_output(pair, right, whens, pending, *, overlap=False, buttons=OLD_BUTTONS):
    initial = (0, 0)
    if right:
        # With the left motor running, the tick skips the override release.
        pair.send(SWITCH_LEFT)
        pair.tick(b"")
        check_motors(pair, initial, (204, 0))
        initial = (204, 0)

    command = (SWITCH_RIGHT if right else SWITCH_LEFT).ljust(64, b"\0")
    levels = (204, 204 if right else 0)
    for device, when in zip(pair.both, whens):
        require(device.read(controller("rumble.timeout"), "B") == (20 if right else 0,),
                "Left timeout")
        stage = partial(device.stage_output, command)
        if overlap:
            reports = usb_during_reply(device, pair.request, switch_feedback(initial),
                                       stage, steps=when)
        else:
            reports, _ = device.usb_frame(when, stage)
        require(device.load(controller("hid_mailbox"), 64) == command,
                "Vibration request in first bank")
        require(device.read(controller("hid_ready_mask"), "B") == (pending,),
                "HID bank consumption")
        if pending:
            standard(reports, buttons, SWITCH_MOTION * 3)
        else:
            require(not reports, "Vibration replaces the periodic IN report")

    current = initial if pending else levels
    check_motors(pair, initial, current)
    pair.check(f"Switch USB vibration at steps {whens}")
    pair.tick(b"" if pending else b"\x30")
    check_motors(pair, current, levels)
    pair.check("Switch feedback on next tick")


def press(pair, direction):
    """Keep A held and change only the four direction bits in Main's sample."""
    sample = bytearray(pair.request[4:28])
    sample[5] |= direction
    pair.request = packet(0x24, sample)
    for device in pair.both:
        require(device.transaction(pair.request) == switch_feedback((0, 0)), "D-pad exchange")
    return pair


class QueuedOutput(TimedInputLoop):
    # The word around the mask of ready HID output banks.
    watched = ((controller("hid_ready_mask"), 4),)


def queue_second(pair, whens):
    """Deliver a second OUT and return the writes of the ready mask."""
    pair.send(SWITCH_LEFT)
    command = SWITCH_RIGHT.ljust(64, b"\0")
    result = []
    for device, when in zip(pair.both, whens):
        device.cpu.take()
        reports, _ = device.usb_frame(when, partial(device.stage_output, command))
        require(not reports, "Second request during first bank consumption")
        writes = tuple(value for kind, address, width, value in device.cpu.take()
                       if kind == "write" and address == device.at(controller("hid_ready_mask")))
        bank = 0 if writes[-1] == 1 else 1
        require(device.load(controller(f"hid_mailbox[{bank}]"), 64) == command,
                "Second HID request")
        result.append(writes)
    return result


def start(elf, app, model=TimedInputLoop):
    pair = SwitchPair(elf, app, model=model)
    pair.start_standard()
    return pair


def around(lasts):
    """Steps around the boundary of each image, and whether they precede it."""
    for offset in (-1, 0, 1, 2):
        yield [last + offset for last in lasts], offset <= 0


@pytest.mark.parametrize("value", range(8))
def test_sampling(elf, app, value):
    lasts = last_steps(lambda whens: [sampled(report)[value] for report in
                                      sample_at(start(elf, app), whens)], *SAMPLING)
    for whens, early in around(lasts):
        check_sampling(start(elf, app), whens, value, early)


@pytest.mark.parametrize("right", (False, True))
def test_vibration(elf, app, right):
    def prepare():
        pair = start(elf, app)
        if right:
            # With the left motor running, the tick skips the override release.
            pair.send(SWITCH_LEFT)
            pair.tick(b"")
            check_motors(pair, (0, 0), (204, 0))
        return pair

    command = SWITCH_RIGHT if right else SWITCH_LEFT
    lasts = last_steps(lambda whens: consumed(prepare(), whens, command), *OUTPUT)
    for (whens, early), overlap in product(around(lasts), (False, True)):
        check_output(start(elf, app), right, whens, not early, overlap=overlap)


@pytest.mark.parametrize("hat", range(len(DIRECTIONS)))
def test_direction(elf, app, hat):
    direction, left = DIRECTIONS[hat]
    lasts = last_steps(lambda whens: consumed(press(start(elf, app), direction), whens,
                                              SWITCH_LEFT), *OUTPUT)
    for whens, early in list(around(lasts))[1:3]:
        pair = press(start(elf, app), direction)
        check_output(pair, False, whens, not early, buttons=bytes((8, 0x80, left)))
        for device in pair.both:
            require(device.read(controller("hat"), "B") == (hat,), "Switch hat direction")


def test_queued_output(elf, app):
    # The worker clears the first bank with separate read, mask and write
    # instructions. An OUT between the read and write can lose its ready bit.
    def writes(whens):
        return queue_second(start(elf, app, QueuedOutput), whens)

    kept = last_steps(lambda whens: [found == (3, 2) for found in writes(whens)], *OUTPUT)
    lost = last_steps(lambda whens: [found[0] == 3 for found in writes(whens)], *OUTPUT)
    for lasts, before, after in ((kept, (3, 2), (3, 0)), (lost, (3, 0), (0, 1))):
        for whens, early in around(lasts):
            pair = start(elf, app, QueuedOutput)
            found = queue_second(pair, whens)
            pending = found[0][-1]
            require(found[0] == found[1], f"HID ready writes at steps {whens}: {found}")
            if whens in (lasts, [last + 1 for last in lasts]):
                require(found[0] == (before if early else after), f"HID ready writes {found}")
            check_motors(pair, (0, 0), (204, 0))
            pair.check(f"Two Switch commands at steps {whens}")
            pair.tick(b"" if pending else b"\x30")
            check_motors(pair, (204, 0), (204, 204 if pending else 0))
            pair.check("Next Switch tick after concurrent bank release")
