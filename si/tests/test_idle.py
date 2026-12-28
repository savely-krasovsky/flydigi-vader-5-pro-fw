"""Tick recovery and the idle thread in the standalone ELF."""

from context import ELAPSED, JIFFIES, TIMER, Contexts
from idle import Startup
from kernel import TICKS


def test_cleanup(elf):
    si = Startup(elf=elf)
    si.boot()
    si.exit_task()
    si.wake_before_deadline()
    si.wake()


def test_elapsed_time(elf):
    si = Contexts(elf=elf)
    si.regs[TIMER + 4] = 120
    si.call("tick_pause", 0, 10000)
    assert si.regs[TIMER] == 64
    si.call("tick_resume", 0, 10000)
    assert si.read(JIFFIES, "I") == (11,)
    assert si.read(TICKS, "I") == (1,)
    assert si.read(ELAPSED, "I") == (0,)
    cycles = (96000000 * 10000 & 0xFFFFFFFF) // 1000000
    assert si.regs[TIMER + 4] == 120 + cycles
    assert si.regs[TIMER + 8] == 959999
    assert si.regs[TIMER] == 65
    si.call("tick_pause", 0, 0xFFFFFFFE)
    si.call("tick_resume", 0, 0xFFFFFFFE)
    assert si.regs[TIMER + 4] == 120 + cycles * 2
    assert si.read(TICKS, "I") == (1,)
