"""Decode the actual Main sample, then follow the axes into Switch reports."""

import struct
from collections import deque

import pytest

from board import INPUT, Board, controller, packet


def negate(value):
    return -value if value != -32768 else value


@pytest.fixture
def si(elf):
    return Board(elf=elf)


def test_full_range(si):
    for value in range(256):
        si.transfer(packet(0x24, bytes([value]) * 24))
        for name in ("lx", "rx"):
            assert si.call("sample_" + name) == value * 257
        for name in ("ly", "ry"):
            assert si.call("sample_" + name) == 65535 - value * 257
        for name in ("lt", "rt"):
            assert si.call("sample_" + name) == value
        assert si.call("sample_battery") == value & 15


def test_gamepad(si):
    # Source indices follow main/base/buttons.h. Only Home and Menu
    # survive from the two high bytes of Main's button word.
    target = {0: 15, 1: 14, 2: 13, 3: 12, 4: 2, 5: 1, 6: 8, 7: 3,
              8: 0, 9: 9, 10: 4, 11: 5, 12: 6, 13: 7, 14: 10, 15: 11,
              24: 17, 27: 16}
    for bit in range(32):
        sample = struct.pack("<5xI13xBB", 1 << bit, 11, 237)
        si.transfer(packet(0x24, sample))
        si.call("gamepad_sample")
        expected = 1 << target[bit] if bit in target else 0
        assert si.read(controller("buttons"), "I") == (expected,)
        assert si.read(controller("lt"), "BB") == (11, 237)


def test_stick_history_rotation(si):
    history = [[-32768, -1, 0, 7], [1, 2, 3, 4],
               [32767, 1600, 0, 2], [4, 5, 6, -7]]
    for axis, samples in enumerate(history):
        si.write(controller(f"axis_history[{axis}]"), "4h", *samples)
    si.write(controller("stick_index"), "B", 2)
    for index in (2, 3, 0, 1, 2):
        si.call("stick_filter")
        for axis, samples in enumerate(history):
            samples[index] = 1024
            assert si.read(controller(f"axis_history[{axis}]"), "4h") == tuple(samples)
        means = tuple(int(sum(samples) / 4) & 0xffff for samples in history)
        assert si.read(controller("axes"), "4H") == means
        assert si.read(controller("stick_index"), "B") == ((index + 1) % 4,)


def test_axis_history(si):
    history = deque([(0,) * 6] * 3, maxlen=3)
    for y in (-32768, 0, 32767, -1, 1, 326, -458):
        sample = bytes(10) + struct.pack("<6h", y, y, 57, -2, negate(y), -3) + bytes(2)
        si.transfer(packet(0x24, sample))
        history.append((-2, y, -3, y, negate(y), 57))
        assert si.call("motion_push") == 57
        assert si.read(controller("motion"), "5h") == (-2, -3, y, y, negate(y))
        si.store(INPUT, b"?" * 64)
        si.call("motion_pack", INPUT)
        packed = b"".join(struct.pack("<6h", *sample) for sample in history)
        assert si.load(INPUT, 64) == b"?" * 23 + packed + b"?" * 5
