"""No ROM scheduler hooks. The CPU takes the timer interrupt and SWI 0."""

import pytest

from context import ELAPSED, JIFFIES, TIMER, Contexts
from kernel import QUEUE


@pytest.fixture
def si(elf):
    return Contexts(elf=elf)


def test_boot_tick(si):
    si.regs[TIMER + 4] = 1234
    si.call("tick_timer_init")
    assert si.regs[TIMER + 4] == 0
    assert si.regs[TIMER + 8] == 959999
    assert si.regs[TIMER] == 65


def test_context_panic(si):
    # RTI transfers control to the task. Exercise the diagnostic that
    # follows it in isolation, outside the task execution trace.
    core = si.cpu
    core.pc = si.symbols["context_panic"]
    for i, reg in enumerate((4, 5, 6, 7, "sp", "usp", "ssp", "reti")):
        value = 0x21000 + 0x100 * i
        core.set_reg(reg, value)
        assert si.run(1) == 1
        assert core.r[0] == value, reg
    halt = core.pc
    assert si.run(16) == 16
    assert core.pc == halt


def test_time_slice(si):
    si.prepare()
    _, first, second = si.tasks
    assert si.start() == second
    assert si.regs[TIMER + 8] == 959999
    si.cpu.set_reg(0, 0x12345678)
    assert si.tick() == first
    assert si.cpu.r[0] == 0
    assert si.tick() == second
    assert si.cpu.r[0] == 0x12345678
    assert si.cpu.get_reg("irq_entries") == 4
    assert si.read(ELAPSED, "I") == (2,)
    assert si.read(JIFFIES, "I") == (12,)


def test_wait_while_lower_priority_task_runs(si):
    si.prepare((0, 1, 5))
    _, low, high = si.tasks
    assert si.start() == high
    si.invoke("semaphore_create", QUEUE, 0)
    assert si.invoke("semaphore_wait", QUEUE, 2) == low
    assert si.tick() == low
    assert si.tick() == high
    assert si.cpu.r[0] == 11
    assert si.invoke("semaphore_wait", QUEUE, 0) == low
    assert si.invoke("semaphore_post", QUEUE) == high
    assert si.cpu.r[0] == 0
