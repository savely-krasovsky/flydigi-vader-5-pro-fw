"""Motor startup, quiet intervals and reporting to Main."""

import pytest

from board import INPUT, Board, controller, packet
from rumble import END, Feedback, LATCHES, LEVELS, PROFILE


@pytest.fixture
def si(elf):
    si = Board(elf=elf)
    si.write(PROFILE, "B", 184)
    si.write(controller("mode"), "B", 18)
    si.write(controller("hid_ready"), "B", 1)
    return si


def test_traced_tick(elf, binary):
    # Both flat images trace instructions. Only the factory inlines the tick.
    si = Feedback(app=binary.read_bytes(), names=elf)
    assert si.at(END) not in si.hooks
    si.advance()
    assert si.symbols["rumble_tick"] in si.visited


def test_channels(si):
    assert si.call("rumble_update", 47, 6) == 204
    for tick in range(11):
        levels = (204 if tick < 10 else 88, 204 if tick < 5 else 55)
        assert si.read(LEVELS, "BB") == levels
        assert si.transfer(packet(0x24))[12:14] == bytes(levels)
        si.call("gamepad_service", budget=180000)
    si.call("rumble_update", 0, 0)
    for _ in range(3):
        si.call("gamepad_service", budget=180000)
        assert si.read(LEVELS, "BB") == (88, 55)
    si.call("gamepad_service", budget=180000)
    assert si.read(LEVELS, "BB") == (0, 0)
    assert [si.read(latch, "B") for latch in LATCHES] == [(0,), (0,)]
    assert si.transfer(packet(0x24))[12:14] == bytes(2)


def test_override(si):
    si.call("rumble_override", 184)
    for _ in range(100):
        si.call("gamepad_service", budget=180000)
    assert si.read(LEVELS, "BB") == (0, 0)
    assert si.read(controller("rumble_override"), "B") == (1,)
    si.call("gamepad_service", budget=180000)
    assert si.read(controller("rumble_override"), "B") == (0,)


def test_switch_transport(elf):
    for wired in (False, True):
        si = Board(elf=elf)
        si.write(PROFILE, "B", 184)
        si.write(controller("switch_usb"), "B", wired)
        # Both transports recognize this special right channel and
        # change the working copy of its amplitude to 170.
        prefix = b"" if wired else bytes(9)
        frame = bytes([16, 5, 128, 56, 0, 0, 194, 0, 15, 0])
        si.store(INPUT, prefix + frame)
        si.call("switch_rumble_receive", INPUT)
        assert si.load(INPUT, len(prefix + frame)) == prefix + frame
        assert si.read(controller("switch_rumble.motor[1].high_amplitude"), "B") == (170,)
        assert si.read(LEVELS, "BB") == (204 if wired else 0, 204)
        assert si.read(controller("rumble.timeout"), "BB") == (20 if wired else 0, 20)
