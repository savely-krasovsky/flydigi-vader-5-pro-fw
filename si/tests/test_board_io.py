"""The wake input gates both the display and the PA14 pulse."""

import pytest

from board_io import BoardIO, DISPLAY
from timers import COUNTERS


@pytest.fixture
def si(elf):
    return BoardIO(elf=elf)


def test_io(si):
    si.prepare_clock()
    si.start_board(0)
    assert si.read(DISPLAY, "I") == (0,)
    assert si.read(COUNTERS, "3I") == (0, 0, 2)
    assert si.regs[0x1E5000] & 0x4000 == 0
    assert si.regs[0x1E5008] & 0xC000 == 0xC000
    assert si.p33.regs[0x809A] & 3 == 3
    assert si.p33.regs[0x809C] & 3 == 3
    si.start_board(0xFFFF)
    assert si.read(DISPLAY, "I") == (1,)
    assert si.read(COUNTERS, "3I") == (0, 0, 2)


def test_pulse_release(si):
    si.prepare_clock()
    output, direction, digital, up, down = 0x1E5000, 0x1E5008, 0x1E500C, 0x1E5010, 0x1E5014
    pulse = 1 << 14
    for reg in (direction, up, down):
        si.regs[reg] = 0xFFFF
    si.call("board_pulse")
    assert si.pulses == 2
    assert si.regs[output] & pulse == 0
    assert si.regs[direction] == 0xFFFF ^ pulse
    assert si.regs[digital] & pulse == pulse
    si.call("board_release_pulse")
    assert si.regs[direction] == 0xFFFF
    assert (si.regs[up], si.regs[down]) == (0xFFFF ^ pulse,) * 2
    assert si.pulses == 2


def test_held(si):
    si.pins[0] = 0
    assert not any(si.call("board_wake_held") for _ in range(17))
    si.pins[0] = 1 << 15
    assert not si.call("board_wake_held")
    si.pins[0] = 0
    assert [si.call("board_wake_held") for _ in range(36)] == ([0] * 17 + [1]) * 2
