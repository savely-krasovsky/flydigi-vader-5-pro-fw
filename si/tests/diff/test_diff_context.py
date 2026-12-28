"""Follow the processor through real tick and context-switch interrupts."""

import random
from collections import Counter

from addresses import at, field, size
from context import ELAPSED, JIFFIES, RATE, Contexts
from kernel import MAX, QUEUE, READY, RUNNING, SCHEDULER, SCHEDULER_WINDOWS, STORAGE, TASKS
from machine import IRQ_STACK, require
from mail_pressure import compare as compare_pressure
from memory import STACKS, SWI_CLEAR
from test_diff_memory import MemoryPair


class SwitchingContexts(Contexts):
    def mmio(self, address, width, write, value):
        # context_irq saved the task's registers on USP. At the final
        # handoff stack_switch must have no C call frame left on SSP.
        if address == SWI_CLEAR and write:
            require(self.cpu.get_reg("sp") == IRQ_STACK, "Extra frame at scheduler handoff")
        return super().mmio(address, width, write, value)


def test_context(elf, app):
    rng = random.Random(0xF52)
    counts = Counter()
    visited = set()
    for priorities, pages in (((0, 1), (3, 5)), ((0, 3, 3), (4, 6, 9)),
                              ((0, 1, 7, 7, 7), (4, 7, 12, 10, 8))):
        windows = (*SCHEDULER_WINDOWS, (JIFFIES, 4), (ELAPSED, 4), (STACKS, size("Stacks")),
                   (0x2D000, 0x3000))
        pair = MemoryPair(elf, app, windows, SwitchingContexts)
        for cpu in pair.both:
            cpu.prepare(priorities, pages)
            first, = cpu.read(RUNNING, "I")
            saved_sp, = cpu.read(first, "I")
            entry, caller, status, *registers = cpu.read(cpu.physical(saved_sp), "19I")
            cpu.start()
            core = cpu.cpu
            # RETS holds a halfword-aligned address in the 27-bit code space.
            caller &= 0x07FFFFFE
            require((core.pc, core.get_reg("rets"), core.get_reg("psr")) == (entry, caller, status),
                    "First task return frame")
            require(list(core.r) == registers, "First task register file")
        pair.check("RTI into first task")
        saved = {}
        for i in range(24):
            registers = [rng.getrandbits(32) for _ in range(16)]
            rets = rng.randrange(at("si_reset"), 0x1E20000, 2)
            status = rng.randrange(16)
            for cpu in pair.both:
                active = cpu.read(RUNNING, "I")[0]
                saved[active] = registers, rets, status
                for reg, value in enumerate(registers):
                    cpu.cpu.set_reg(reg, value)
                cpu.cpu.set_reg("rets", rets)
                cpu.cpu.set_reg("psr", status)
                selected = cpu.tick()
                state = cpu.cpu.r, cpu.cpu.get_reg("rets"), cpu.cpu.get_reg("psr")
                if selected in saved:
                    require(state == saved[selected], "Interrupted registers changed")
            pair.check("tick and task return")
            require(pair.factory.cpu.r == pair.rebuilt.cpu.r, "Task register file")
            entries = [cpu.cpu.get_reg("irq_entries") for cpu in pair.both]
            require(entries[0] == entries[1], "IRQ count")
        # Exercise the signed rate returned by the BR23 clock driver.
        for rate in (24000000, 48000000, 96000000, 123456789, 0x80000000, 0xFFFFFFFF):
            for cpu in pair.both:
                cpu.write(RATE, "I", rate)
            pair.call("tick_stop")
            pair.call("tick_restart")
            pair.call("tick_start")
            pair.call("tick_timer_init")
        cases, coverage = pair.results()
        counts.update(cases)
        visited.update(coverage)
    return counts, visited


def test_blocking(elf, app):
    # A suspended C call saves its own PC, locals, and stack depth. Compare
    # the public task state and the result once the call really returns.
    factory, rebuilt = Contexts(app=app), Contexts(elf=elf)
    counts = Counter()
    source, peek, target = STORAGE + 8, STORAGE + 12, STORAGE + 16
    for machine in (factory, rebuilt):
        machine.prepare((0, 1, 7))
        machine.call("queue_init", 1, 4, STORAGE, QUEUE, 0)
        machine.write(source, "III", 0x12345678, 0, 0)
        machine.start()
        machine.count_calls("interrupt_lock", "interrupt_unlock")
    idle, low, high = factory.tasks
    priority = low + field("Task.priority")

    def run(name, args, expected, result=None):
        """Call a service, or without arguments let a tick arrive."""
        states = []
        for machine in (factory, rebuilt):
            task = machine.tick() if args is None else machine.invoke(name, *args)
            require(task == expected, f"{name}: wrong task {task:#x}")
            if result is not None:
                require(machine.cpu.r[0] == result, f"{name}: wait result")
            regions = [(QUEUE, size("Queue")), (STORAGE, 20), (SCHEDULER, 52), (READY, 268),
                       (ELAPSED, 4), (JIFFIES, 4), (TASKS + 4, 88),
                       (low + 4, 88), (high + 4, 88)]
            states.append(([machine.load(a, n) for a, n in regions],
                           machine.cpu.get_reg("irq_entries"), machine.cpu.get_reg("icfg"),
                           machine.take_calls()))
        require(states[0] == states[1], f"{name}: scheduler or queue divergence")
        counts[name] += 1

    # Two tasks block on the same empty FIFO. The first delivery wakes the
    # reader peeking at its head, which in turn wakes the consuming reader.
    run("queue_receive", (QUEUE, peek, MAX, 1), low)
    run("queue_receive", (QUEUE, target, 5, 0), idle)
    run("queue_send", (QUEUE, source), high, 1)
    require(factory.read(peek, "II") == (0x12345678, 0), "Popped during peek")
    run("task_delay", (1,), low, 1)
    require(factory.read(target, "I") == (0x12345678,), "Pending queue receiver")
    run("delay expired", None, high)
    run("queue_send", (QUEUE, source), high, 1)
    run("queue_send", (QUEUE, source), high, 0)
    run("queue_receive", (QUEUE, target, 0, 0), high, 1)
    # Expiring a blocked receive must leave the destination untouched
    # and unlink the waiter, whether it would have consumed or peeked.
    for peek_only in (0, 1):
        sentinel = 0xfeedbeef ^ peek_only
        for machine in (factory, rebuilt):
            machine.write(target, "I", sentinel)
        run("queue_receive", (QUEUE, target, 2, peek_only), low)
        run("waiting for data", None, low)
        run("receive timeout", None, high, 0)
        require(factory.read(target, "I") == (sentinel,), "Timed out receive copied data")
    # An IRQ sender can leave the preemption request to its caller. The
    # current task peeks before yielding. It wakes the second reader, so
    # both peeks finish before the consuming reader releases the slot.
    for machine in (factory, rebuilt):
        machine.write(STORAGE+4, "4I", 0, 0xC0FFEE, 0, 0)
    run("queue_receive", (QUEUE, peek, MAX, 1), low)
    run("queue_receive", (QUEUE, target, MAX, 0), idle)
    run("queue_send_irq", (QUEUE, source, 0), idle)
    run("queue_receive", (QUEUE, STORAGE+4, 0, 1), high, 1)
    require(factory.read(STORAGE+4, "4I") == (0xC0FFEE, 0xC0FFEE, 0xC0FFEE, 0),
            "Two peeks before the waiting consumer runs")
    run("task_delay", (1,), low, 1)
    require(factory.read(target, "I") == (0xC0FFEE,), "Consume after both peeks")
    run("task_delay", (1,), idle, 1)
    run("wake readers", None, high)

    # A tick wakes the sender after the receiver observes an empty queue
    # but before it suspends scheduling. On resumption the reader must
    # see the posted item before joining the queue's waiter list.
    run("task_delay", (1,), low)
    for machine in (factory, rebuilt):
        machine.write(source, "I", 0xA551)
        cpu = machine.cpu
        suspend = machine.symbols["scheduler_suspend"]
        stops = (suspend, suspend + 0x2000000)
        for address in stops:
            cpu.add_breakpoint(address)
        cpu.set_reg("rets", cpu.pc)
        for i, arg in enumerate((QUEUE, target, 5, 0)):
            cpu.set_reg(i, arg)
        cpu.pc = machine.symbols["queue_receive"]
        require(machine.resume(cpu.pc, 5000, stops) in stops, "Wait preparation")
        for address in stops:
            cpu.del_breakpoint(address)
    run("wake sender", None, high)
    run("queue_send", (QUEUE, source), high, 1)
    run("task_delay", (1,), low, 1)
    require(factory.read(target, "I") == (0xA551,), "Reader rechecks queue after preemption")
    run("wake sender", None, high)
    run("semaphore_create", (QUEUE, 0), high)
    for timeout in (1, 2, 3, 10, 31):
        run("semaphore_wait", (QUEUE, timeout), low)
        for _ in range(timeout - 1):
            run("sleeping", None, low)
        run("timed out", None, high, 11)
    run("semaphore_wait", (QUEUE, 0), low)
    run("semaphore_post", (QUEUE,), high, 0)
    run("mutex_create", (QUEUE,), high)
    run("task_delay", (1,), low)
    run("mutex_lock", (QUEUE, 0), low, 0)
    run("delay expired", None, high)
    run("mutex_lock", (QUEUE, 0), low)
    require(factory.read(priority, "I") == (7,), "Priority was not inherited")
    run("mutex_unlock", (QUEUE,), high, 0)
    require(factory.read(priority, "I") == (1,), "Priority was not restored")

    # Sleep while holding the mutex. The blocked owner inherits the
    # priority without moving to a ready list. The waiter's timeout does
    # not restore that priority. Unlocking the last mutex does.
    run("mutex_unlock", (QUEUE,), high)
    run("task_delay", (1,), low)
    run("mutex_lock", (QUEUE, 0), low, 0)
    run("task_delay", (3,), idle)
    run("waiter wakes", None, high)
    run("mutex_lock", (QUEUE, 1), idle)
    require(factory.read(priority, "I") == (7,), "Delayed owner priority")
    run("waiter timeout", None, high, 11)
    # Wake both tasks on the same tick. The owner was queued first at
    # that deadline. Dropping the inherited priority preempts its unlock.
    run("task_delay", (1,), idle)
    run("owner wakes", None, low)
    require(factory.read(priority, "I") == (7,) and
            factory.read(QUEUE + field("Queue.holder"), "I") == (low,),
            "Owner lost its priority or mutex after waiter timeout")
    run("mutex_unlock", (QUEUE,), high)
    require(factory.read(priority, "I") == (1,) and
            factory.read(QUEUE + field("Queue.count"), "I") == (1,),
            "Release without a pending waiter")
    run("task_delay", (1,), low)
    extra, visited = compare_pressure(elf, app)
    counts.update(extra)
    return counts, factory.coverage() | visited
