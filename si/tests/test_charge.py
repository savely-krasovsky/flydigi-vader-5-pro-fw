"""Compare the SI report and the charger event debounce thresholds."""

import pytest

from charger_start import BOARD_CHARGER, ONLINE, ChargerStart
from charging import Charging, DETECT, FULL_TIMER, INPUT_POWER, INPUT_TIMER, LDO5V, LVCMP, SOURCE
from timers import HIGH, NORMAL, timers

CHG_WKUP, CHG_CON0 = 0x18, 0x1A
CHARGE_ENABLE, CHARGE_BANDGAP = 1 << 0, 1 << 1
CHARGE_LEVEL_DETECT, CHARGE_EDGE_DETECT, CHARGE_WAKE_ENABLE = 1 << 0, 1 << 1, 1 << 4


@pytest.fixture
def si(elf):
    si = Charging(elf=elf)
    si.prepare(off_filter=3)
    return si


def test_power(si):
    si.p33.regs[LVCMP] = DETECT
    si.call("charger_input_wake")
    for _ in range(50):
        si.poll()
    assert si.link() == 0
    si.poll()
    assert si.events == [("charge", 4), ("charge", 0)]
    # START reports external power. SI leaves the BR23 charger and its wake source off.
    assert si.p33.regs[CHG_CON0] & (CHARGE_ENABLE | CHARGE_BANDGAP) == 0
    wake = CHARGE_LEVEL_DETECT | CHARGE_EDGE_DETECT | CHARGE_WAKE_ENABLE
    assert si.p33.regs.get(CHG_WKUP, 0) & wake == 0
    assert si.read(INPUT_TIMER, "I") == (0,)
    assert si.link() == 1
    assert si.link(flags=128) == 1
    assert si.link(flags=128, state=1) == 2

    # One low sample clears the report while the charger stays online.
    # The same timer must restore the report without another wake or START.
    si.p33.regs[LVCMP] = 0
    si.call("charger_input_wake")
    si.poll()
    assert si.events == []
    assert si.read(ONLINE, "B") == (1,)
    assert si.link() == 0
    si.p33.regs[LVCMP] = DETECT
    for _ in range(50):
        si.poll()
        assert si.events == []
    assert si.link() == 0
    si.poll()
    assert si.events == []
    assert si.link() == 1

    si.p33.regs[LVCMP] = 0
    si.call("charger_input_wake")
    si.poll()
    assert si.link() == 0
    for _ in range(12):
        si.poll()
    assert si.events == []
    si.poll()
    assert si.events == [("charge", 1), ("charge", 5)]


def test_keep(si):
    si.p33.regs[LDO5V] = DETECT
    si.call("charger_input_wake")
    for _ in range(51):
        si.poll()
    assert si.events == [("charge", 3)]
    assert si.link() == 0


def test_full(si):
    # Soundbox 0.0.6 switches to a 10 ms timer on the 51st false wake.
    si.p33.regs.update({LVCMP: DETECT, SOURCE: 0})
    for _ in range(51):
        si.call("charger_full_wake")
        for _ in range(3):  # Two missed samples, then collect the cancelled timer.
            si.poll()
            assert si.events == []
    assert not list(timers(si, HIGH))
    assert not list(timers(si, NORMAL))

    si.p33.regs[SOURCE] = 64
    si.call("charger_full_wake")
    for _ in range(25):
        si.poll()
    assert si.events == []
    si.poll()
    assert si.events == [("charge", 2)]
    assert si.read(FULL_TIMER, "I") == (0,)


def test_detection(elf):
    for count in (0, 5, 6, 20):
        si = ChargerStart(elf=elf)
        assert si.read(BOARD_CHARGER, "6BH") == (1, 0, 8, 4, 0, 0, 100)
        si.prepare([0] * (20 - count) + [1] * count, 15)
        si.call("charger_start", 0, BOARD_CHARGER, budget=30000)
        assert si.periods == [24000] * 20
        assert si.p33.regs[CHG_CON0] & (CHARGE_ENABLE | CHARGE_BANDGAP) == 0
        assert si.p33.regs[0x1B] == 8
        assert si.p33.regs[0x1C] == 64
        assert si.p33.regs[0x90] & 128 == 0
        assert si.read(ONLINE, "BB") == (int(count >= 6), 1)
        assert si.read(INPUT_TIMER, "I") == (int(count >= 6),)
        assert si.p33.regs[CHG_WKUP] & 64 == (64 if count < 6 else 0)
        assert si.read(INPUT_POWER, "B") == (0,)
