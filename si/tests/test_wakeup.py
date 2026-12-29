"""Pin routes and simultaneous charger events on the RTC interrupt."""

from addresses import at
from charging import FULL_TIMER, INPUT_TIMER
from p33 import SET
from wakeup import IRQ, RTC, Wakeup


def test_profile(elf):
    si = Wakeup(elf=elf)
    si.configure()
    assert si.p33.regs[0x90] == 6
    assert si.p33.regs[0x91] == 4
    assert si.p33.regs[0xC1] == 15
    assert si.p33.regs[0xC2] == 56
    assert si.regs[0x1E5008] & (1 << 15)
    assert si.regs[0x1E5100] & 64
    si.p33.regs.update({0x93: 6, 0xA8: 2})
    assert si.call("wake_sources") == 2


def test_enable_order(elf):
    si = Wakeup(elf=elf)
    mask = at("wake_mask")
    accesses = []
    si.p33.observe = lambda op, reg, value: accesses.append(
        (op, reg, value, si.read(mask, "B")[0]))
    for channel in range(8):
        bit = 1 << channel
        for prior in (0, 0x55, 0xAA, 0xFF):
            si.write(mask, "B", prior)
            si.p33.regs[0x90] = prior
            accesses.clear()
            si.call("power_wakeup_index_enable", channel)
            # Clear pending first, then arm the hardware before updating RAM.
            assert accesses == [(SET, 0x92, bit, prior), (SET, 0x90, bit, prior)]
            assert si.p33.regs[0x90] == prior | bit
            assert si.read(mask, "B") == (prior | bit,)


def test_charger(elf):
    si = Wakeup(elf=elf)
    si.configure()
    si.regs[RTC] |= 1
    si.p33.regs.update({0xA8: 72, 0xA9: 7})
    for _ in range(2):
        si.interrupt(IRQ)
        assert si.read(INPUT_TIMER, "I") == (1,)
        assert si.read(FULL_TIMER, "I") == (2,)
    for reg in (0xA1, 0xA2, 0xA3):
        assert si.p33.regs[reg] & 64
