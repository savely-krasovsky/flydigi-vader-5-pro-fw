"""Tick recovery and the idle thread in the standalone ELF."""

import pytest

from addresses import at, field
from context import ELAPSED, JIFFIES, TASK_ENTRY, TIMER, Contexts
from idle import NAME, Startup
from kernel import SCHEDULER, TICKS, members


def test_cleanup(elf):
    si = Startup(elf=elf)
    si.boot()
    si.exit_task()
    si.wake_before_deadline()
    si.wake()


@pytest.mark.parametrize("caller, preempts", [(b"app_core", True), (b"systimer", False)])
def test_preemption_during_task_creation(elf, caller, preempts):
    si = Startup(elf=elf)
    si.start_stacks()
    si.start_task(caller)
    parent = si.entries[TASK_ENTRY]
    waiting = at("xTasksWaitingTermination")
    irqs = si.cpu.get_reg("irq_entries")
    stacks, = si.read(at("stacks", "used"), "B")
    free, = si.read(at("heap_available"), "I")

    # sys_event (priority 7) deletes itself on entry. It preempts app_core
    # (priority 1) inside task_create but must wait for systimer (priority 7).
    si.write(NAME, "12s", b"sys_event")
    assert si.invoke("task_create", si.at("vTaskDelete"), 0, NAME) == parent
    if preempts:
        assert si.cpu.get_reg("irq_entries") == irqs + 2
        child, = members(si, waiting)
    else:
        assert si.cpu.get_reg("irq_entries") == irqs
        assert not list(members(si, waiting))
        first, child = members(si, at("pxReadyTasksLists", "[7]"))
        assert first == parent
    assert si.load(child + field("Task.name"), 10) == b"sys_event\0"
    assert si.read(SCHEDULER, "I") == (3,)
    assert si.read(at("stacks", "used"), "B") == (stacks + 1,)
    assert si.read(at("heap_available"), "I")[0] < free

    # Only IDLE may free the stack of a task that deleted itself.
    assert si.invoke("os_time_dly", 1, allow_idle=True) is None
    assert not list(members(si, waiting))
    assert si.read(SCHEDULER, "I") == (2,)
    assert si.read(at("stacks", "used"), "B") == (stacks,)
    assert si.read(at("heap_available"), "I") == (free,)
    assert si.tick() == parent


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
