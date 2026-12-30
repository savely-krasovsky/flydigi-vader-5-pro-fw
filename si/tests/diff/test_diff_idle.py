"""Suspend and resume the 100 Hz scheduler across shorter and longer sleeps."""

import itertools

from addresses import at, field, size
from context import ELAPSED, JIFFIES, RATE, TASK_ENTRY, TIMER, Contexts
from idle import NAME, Startup
from kernel import (DEADLINE, DELAYS, MASK, MAX, PENDING_READY, QUEUE, READY, SCHEDULER,
                    SCHEDULER_RAM, SCHEDULER_WINDOWS, STORAGE, SUSPENDED, TICKS, WRAPS, YIELD,
                    members, seed_scheduler)
from machine import require
from test_diff_kernel import KernelPair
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
        expected = pair.call("prvGetExpectedIdleTime", result=True)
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


def sleeping_reader(elf, app, now, usec):
    # A blocked receive sets the deadline three ticks ahead.
    target = STORAGE + 4
    receivers = QUEUE + field("Queue.receivers")
    windows = (*SCHEDULER_WINDOWS, (ELAPSED, 4), (JIFFIES, 4), (SLEEP, 9),
               (QUEUE, size("Queue")), (STORAGE, 12))
    pair = KernelPair(elf, app, windows, Contexts)
    for device in pair.both:
        device.prepare((0, 7), (5, 10))
        device.call("xQueueGenericCreateStatic", 1, 4, STORAGE, QUEUE, 0)
        device.write(target, "I", 0xFEEDBEEF)
        device.write(TICKS, "I", now)
        device.start()
    idle, reader = pair.factory.tasks
    for task in pair.factory.tasks:
        pair.follow_task(task)

    def run(name, *args, masked=False):
        for device in pair.both:
            require(device.invoke(name, *args, masked=masked) == idle, f"{name}: early wake")
        pair.check(name)

    run("xQueueGenericReceive", QUEUE, target, 3, 0)
    require(pair.factory.read(DEADLINE, "I") == (now + 3,), "Queue deadline")
    run("vTaskSuspendAll", masked=True)
    run("tick_pause", 0, 30000, masked=True)
    run("tick_resume", 0, usec, masked=True)
    run("xTaskResumeAll")
    return pair, reader, receivers, target


def test_late_wake(elf, app):
    pair, reader, receivers, target = sleeping_reader(elf, app, 10, 40000)
    # Stepping the clock does not remove the waiter. The first timer IRQ does.
    for device in pair.both:
        require(device.read(TICKS, "I") == (14,), "Late wake")
        require(list(members(device, DELAYS)) == list(members(device, receivers)) == [reader],
                "Waiter released before the first tick")
        require(device.tick() == reader and device.cpu.r[0] == 0, "Reader timeout")
        require(device.read(TICKS, "I") == (15,) and device.read(DEADLINE, "I") == (MAX,),
                "Tick after wake")
        require(not list(members(device, DELAYS)) and not list(members(device, receivers)),
                "Dangling queue waiter")
        require(device.read(target, "I") == (0xFEEDBEEF,), "Read from empty queue")
    pair.check("timed out reader")
    return pair.results()


def test_wake_at_wrap(elf, app):
    # Sleep reaches the deadline exactly. The first tick swaps the delay lists
    # before expiring the old one. A queue send can still wake its reader.
    pair, reader, receivers, target = sleeping_reader(elf, app, MAX - 3, 30000)
    for device in pair.both:
        require(device.read(TICKS, "I") == (MAX,), "Final tick before wrap")
        require(device.tick() == device.tasks[0], "Timeout at wrap")
        require(device.read(TICKS, "I") == (0,) and device.read(WRAPS, "I") == (1,),
                "Tick count did not wrap")
        require(device.read(at("pxOverflowDelayedTaskList"), "I") == (device.at(DELAYS),) and
                list(members(device, DELAYS)) == list(members(device, receivers)) == [reader],
                "Reader lost across wrap")
    pair.check("reader at tick wrap")
    for device in pair.both:
        device.write(STORAGE + 8, "I", 0x12345678)
        require(device.invoke("xQueueGenericSend", QUEUE, STORAGE + 8, 0, 0) == reader and
                device.cpu.r[0] == 1, "Wake reader by send")
        require(device.read(target, "I") == (0x12345678,) and
                not list(members(device, DELAYS)) and not list(members(device, receivers)),
                "Delivery after wrap")
    pair.check("reader after tick wrap")
    return pair.results()


def test_startup(elf, app):
    windows = (*SCHEDULER_RAM,
               (at("stacks"), size("Stacks")), (ELAPSED, 4), (JIFFIES, 4))
    pair = MemoryPair(elf, app, windows, Startup)
    for method in (Startup.boot, Startup.exit_task, Startup.wake_before_deadline, Startup.wake):
        for device in pair.both:
            method(device)
        pair.check(method.__name__)
    # IDLE can run again between restoring the clock and the first tick IRQ.
    # The previous deadline is still visible during its second sleep check.
    for device in pair.both:
        device.write(TICKS, "I", 14)
        device.write(DEADLINE, "I", 13)
        device.wake()
        require(device.read(DEADLINE, "I") == (13,), "Idle changed the overdue deadline")
    pair.check("idle after a late wake")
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
        device.start_task(b"sys_event")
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
