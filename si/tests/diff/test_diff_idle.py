"""Suspend and resume the 100 Hz scheduler across shorter and longer sleeps."""

import itertools

from addresses import at, size
from context import ELAPSED, JIFFIES, RATE, TASK_ENTRY, TIMER, Contexts
from idle import IDLE_HANDLE, NAME, Startup
from kernel import (DEADLINE, MASK, PENDING_READY, READY, SCHEDULER, SCHEDULER_WINDOWS,
                    SUSPENDED, TICKS, YIELD, seed_scheduler)
from machine import require
from test_diff_memory import MemoryPair

SLEEP = at("sleep_cycles")
FOREVER = 0xFFFFFFFE


def test_idle(elf, app):
    windows = (*SCHEDULER_WINDOWS, (ELAPSED, 4), (JIFFIES, 4), (SLEEP, 9))
    pair = MemoryPair(elf, app, windows, Contexts)
    for device in pair.both:
        seed_scheduler(device, (0,))
    for pending, reschedule, blocked in itertools.product((0, 1), repeat=3):
        for device in pair.both:
            device.write(SCHEDULER, "I", 2)
            device.write(PENDING_READY, "I", pending)
            device.write(YIELD, "I", reschedule)
            device.write(SUSPENDED, "I", blocked)
        state = pair.call("eTaskConfirmSleepModeStatus", result=True)
        require(state == (0 if pending or reschedule else 1 + blocked), "Sleep policy")
    for ready, count, priority in itertools.product((1, 3, 129), (1, 2), (0, 3)):
        for device in pair.both:
            seed_scheduler(device, (priority,), now=0xFFFFFFF0)
            device.write(MASK, "I", ready)
            device.write(READY, "I", count)
            device.write(DEADLINE, "I", 5)
        expected = pair.call("idle_ticks", result=True)
        actual = pair.call("xGetExpectedIdleTime", result=True)
        require(actual == expected, "Power manager and scheduler idle estimates")

    # A wake one tick after the deadline trips the Soundbox vTaskStepTick
    # assertion. The SI clock still accounts for the entire sleep.
    for device in pair.both:
        seed_scheduler(device, (0,), now=10)
        device.write(DEADLINE, "I", 13)
        device.write(RATE, "I", 24000000)
        device.regs[TIMER + 4] = 0
    pair.call("tick_pause", 0, 40000)
    pair.call("tick_resume", 0, 40000)
    require(pair.factory.read(TICKS, "I") == (14,), "Late wake")

    for rate, saved, duration in itertools.product(
            (24000000, 96000000, 123456789, 0x80000000, 0xFFFFFFFF), (0, 1000, 959998, 959999),
            (0, 1, 45, 100, 9999, 10000, 10001, 803456, FOREVER, 0xFFFFFFFF)):
        for device in pair.both:
            device.write(TICKS, "I", 0xFFFFFFF0)
            device.write(DEADLINE, "I", 5)
            device.write(RATE, "I", rate)
            device.regs[TIMER + 4] = saved
        pair.call("tick_pause", 0, duration)
        pair.call("tick_resume", 0, duration)
        signed = rate if rate < 1 << 31 else rate - (1 << 32)
        period = abs(signed) // 100
        if signed < 0:
            period = -period
        require(pair.factory.regs[TIMER + 8] == (period - 1) & 0xFFFFFFFF, "Signed tick period")
    return pair.results()


def test_startup(elf, app):
    windows = ((SCHEDULER, 52), (IDLE_HANDLE, 4), (READY, 268),
               (at("stacks"), size("Stacks")), (ELAPSED, 4), (JIFFIES, 4))
    pair = MemoryPair(elf, app, windows, Startup)
    for method in (Startup.boot, Startup.exit_task, Startup.wake_before_deadline, Startup.wake):
        for device in pair.both:
            method(device)
        pair.check(method.__name__)
    counts, coverage = pair.results()

    # The SI application tasks all have higher priorities. Exercise the
    # kernel API with one additional worker sharing the idle priority.
    pair = MemoryPair(elf, app, windows, Startup)
    entry, handle = TASK_ENTRY + 2, NAME + 32
    for device in pair.both:
        device.start_stacks()
        device.write(NAME, "12s", b"worker")
    require(pair.call("xTaskCreate", entry, NAME, 256, 0, 0, handle, result=True) == 1,
            "Cannot create priority-zero task")
    for device in pair.both:
        worker, = device.read(handle, "I")
        device.track_task(entry, worker)
        device.start_event()
        require(device.invoke("os_time_dly", 3) == worker, "First ready worker")
    pair.check("shared idle priority")
    for device in pair.both:
        # A voluntary yield switches to idle, which yields straight back
        # before reaching the halt instruction.
        irqs = device.cpu.get_reg("irq_entries")
        worker = device.entries[entry]
        require(device.invoke("os_time_dly", 0) == worker, "Idle priority rotation")
        require(device.cpu.get_reg("irq_entries") == irqs + 2, "Worker to idle and back")
    pair.check("idle yield")
    for device in pair.both:
        require(device.invoke("os_time_dly", 1, allow_idle=True) is None,
                "Idle should wait while both workers sleep")
        require(device.tick() == device.entries[entry], "Wake priority-zero task on tick")
    pair.check("idle worker delay")
    calls, seen = pair.results()
    return counts + calls, coverage | seen
