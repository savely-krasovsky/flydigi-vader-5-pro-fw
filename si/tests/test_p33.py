"""Register side effects observed through the PI32v2 SPI controller."""

from board import Board
from flash import Flash, SFC
from kernel import LOCK_DEPTH
from p33 import DATA


def test_rtc_bank(elf):
    si = Flash(elf=elf)
    si.call("sfc_sleep")
    assert not si.regs[SFC] & 1
    si.call("local_irq_disable")
    si.p33.latency = 4
    si.call("p33_tx_1byte", 0x398, 0xB3)
    si.call("p33_tx_1byte", 0x8398, 1)
    si.call("P33_CON_SET", 0x398, 4, 2, 0xFD)
    assert si.call("p33_rx_1byte", 0x8398) == 1
    assert not si.regs[SFC] & 1
    assert si.read(LOCK_DEPTH, "I") == (1,)
    si.call("local_irq_enable")
    assert si.p33.regs == {0x398: 0x93, 0x8398: 1}
    assert [v for a, v in si.p33.accesses if a == DATA] == [
        3, 0x98, 0xB3, 3, 0x98, 1, 0x83, 0x98, 0x5E, 3, 0x98, 0x93, 0x83, 0x98, 0x5E]


def test_reset(elf):
    si = Board(elf=elf)
    si.p33.regs[0xA0] = 0xA5
    si.call("p33_soft_reset")
    assert si.events == [("reset",)]
    assert si.p33.regs[0xA0] == 0xB5
