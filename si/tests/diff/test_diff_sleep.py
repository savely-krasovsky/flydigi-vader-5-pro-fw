"""Power manager registration, vetoes and ordered callback dispatch."""

import itertools
import random

from addresses import at, field, size
from board import controller
from context import JIFFIES
from kernel import (DEADLINE, LOCK_DEPTH, SCHEDULER, SCHEDULER_WINDOWS, SUSPENDED, YIELD,
                    seed_scheduler)
from machine import require
from sleep import (CLIENT, POWER, SYSTEM, TIMERS, USB_IDLE, Peripherals, Sleep,
                   peripheral_registers)
from test_diff_memory import MemoryPair


def idle_registry(pair):
    targets = ((b"usb", "usb_idle"), (b"otg", "otg_idle"), (b"hi_systimer", "timer_high_idle"))
    for cpu in pair.both:
        start = cpu.symbols["lp_target_begin"]
        end = cpu.symbols["lp_target_end"]
        require(end-start == size("lp_target")*len(targets), "Idle target registry")
        for index, (expected, callback) in enumerate(targets):
            name, handler = cpu.read(start + size("lp_target")*index, "II")
            require(cpu.load(name, len(expected)+1) == expected+b"\0", "Idle target order")
            require(handler == cpu.symbols[callback], f"Idle callback for {expected!r}")

            def poll(*_, machine=cpu, target=index):
                machine.events.append(target)
                return samples[len(machine.events)-1]

            cpu.hook(handler, poll)

    # All callbacks run twice in registry order, even after an early veto.
    for samples in ((0, 1, 0, 1, 0, 1), (1, 0, 1, 1, 1, 1), (1, 1, 1, 0, 1, 1)):
        for cpu in pair.both:
            seed_scheduler(cpu, (0,))
            cpu.write(SCHEDULER, "I", 2)
            cpu.write(DEADLINE, "I", 27)
            cpu.write(SUSPENDED, "I", 0)
            cpu.write(YIELD, "I", 0)
        timeout = pair.call("sleep_timeout", 0, result=True)
        require(timeout == (270000 if all(samples[1::2]) else 0), "Only the second poll counts")
        for cpu in pair.both:
            require(cpu.events == [0, 0, 1, 1, 2, 2], "Poll every idle target twice")


def failed_registration(pair):
    # Let the reset command return so both callers must handle the failed
    # allocation without changing either list or retaining a stale handle.
    before = pair.factory.load(POWER, field("PowerState.duration"))

    def irq_state(cpu):
        return cpu.read(LOCK_DEPTH, "I")[0], cpu.cpu.get_reg("icfg")

    for cpu in pair.both:
        def deny(length, *_, cpu=cpu):
            cpu.events.append(("allocate", length, irq_state(cpu)))
            return 0

        def reset(*_, cpu=cpu):
            cpu.events.append("reset")
            return 1

        cpu.hook("malloc", deny)
        cpu.hook("p33_soft_reset", reset)
        cpu.hook("sleep_timer_rearm",
                 lambda *_, cpu=cpu: cpu.events.append(("rearm", irq_state(cpu))))

    pair.call("sleep_register")
    require(pair.factory.read(CLIENT, "I") == (0,), "Scheduler clears the previous handle")
    for cpu in pair.both:
        require(cpu.events == [("allocate", size("PowerClient"), (0, 0x300)), "reset"],
                "Scheduler allocation failure")

    # Only the timer handoff belongs to the controller critical section.
    # The allocator must see the caller's previous mask, even when nested.
    for depth, mask in ((1, 0x100), (0, 0x300)):
        for cpu in pair.both:
            cpu.write(LOCK_DEPTH, "I", depth)
            cpu.cpu.set_reg("icfg", mask)
        result = pair.call("radio_power_register", 0, 0, result=True)
        require(result == 0, "Radio client allocation failure")
        for cpu in pair.both:
            require(cpu.events == [("rearm", (depth + 1, 0x100)),
                                   ("allocate", size("PowerClient"), (depth, mask)), "reset"],
                    "Radio registration order and interrupt mask")
            require(irq_state(cpu) == (depth, mask), "Radio registration restores interrupt state")
            require(cpu.load(POWER, field("PowerState.duration")) == before,
                    "Failure preserves both power client lists")


def test_sleep(elf, app):
    pair = MemoryPair(elf, app, (*SCHEDULER_WINDOWS, (POWER, 360), (CLIENT, 4),
                                (at("sleep_cycles"), 4), (at("paused_count"), 4),
                                (at("tick_paused"), 1), (JIFFIES, 4)), Sleep)
    for device in pair.both:
        device.register()
    pair.check("register")
    for usb, timer, pending, forever in itertools.product((0, 1, 2, 3, 0x100, 0xFFFFFFFF),
                                                          (False, True), (0, 1), (0, 1)):
        for device in pair.both:
            seed_scheduler(device, (0,))
            device.write(SCHEDULER, "I", 2)
            device.write(TIMERS, "I", 0 if timer else TIMERS)
            device.write(USB_IDLE, "I", usb)
            device.write(DEADLINE, "I", 27)
            device.write(SUSPENDED, "I", forever)
            device.write(YIELD, "I", pending)
        usec = pair.call("power_timeout", SYSTEM, result=True)
        permitted = (usb & 1) and not timer and not pending
        expected = (0xFFFFFFFE if forever else 270000) if permitted else 0
        require(usec == expected, "USB or high timer veto")
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "Watchdog writes")
        if usec:
            pair.call("power_suspend", SYSTEM, usec)
            pair.call("__low_power_sys_resume", usec)
    idle_registry(pair)
    failed_registration(pair)
    return pair.results()


def test_clients(elf, app):
    first, ops, timeout = 0x18800, 0x18C00, 0x1DF1000
    pair = MemoryPair(elf, app, ((POWER, 360), (first, 96)), Sleep)
    for device in pair.both:
        device.write(SYSTEM, "2I", SYSTEM, SYSTEM)
        for i in range(4):
            device.write(ops + size("PowerOps") * i, "9I",
                         0, timeout, timeout + 2, timeout + 4, timeout + 6,
                         0, 0, 0, 0)
        for i in range(4):
            def callback(context, usec, *_, index=i, board=device):
                board.events.append((index, context, usec if index >= 2 else None))
                return (8000, 5000, 0, 1000)[context] if index == 0 else None
            device.hook(timeout + 2 * i, callback)
    for i, expected in enumerate((0, 0, 8000, 5000, 0, 0)):
        # First omit the operations table, then supply an empty table.
        table = 0 if i == 0 else ops + size("PowerOps") * (4, 0, 1, 2, 3)[i - 1]
        for device in pair.both:
            device.write(first + size("PowerClient") * i + field("PowerClient.context"),
                         "2I", max(i - 2, 0), table)
        pair.call("list_link_tail", first + size("PowerClient") * i, SYSTEM)
        usec = pair.call("power_timeout", SYSTEM, result=True)
        require(usec == expected and pair.factory.events == pair.rebuilt.events, "Timeout minimum")
    pair.call("power_suspend", SYSTEM, 777)
    require(pair.factory.events == pair.rebuilt.events ==
            [(phase, index, None if phase == 1 else 777)
             for phase in (1, 2) for index in range(4)], "Suspend order")
    # Resume is mandatory for clients with an operations table.
    for device in pair.both:
        device.write(first + size("PowerClient") + field("PowerClient.ops"), "I", 0)
        device.write(at("power", "suspended"), "B", 1)
    pair.call("__low_power_sys_resume", 653)
    require(pair.factory.events == pair.rebuilt.events ==
            [(3, i, 653) for i in range(4)], "Resume order")
    return pair.results()


def test_peripherals(elf, app):
    rng = random.Random(0x1E0DC1E)
    pair = MemoryPair(elf, app, ((POWER, 360),), Peripherals)
    for _ in range(16):
        registers = {a: rng.getrandbits(32) for a in peripheral_registers()}
        for device in pair.both:
            device.regs.update(registers)
        pair.call("power_io_save")
        for device in pair.both:
            require(device.read(at("power", "saved"), "37I") == tuple(registers.values()),
                    "Retained settings")
            for address in registers:
                device.regs[address] = 0
        pair.call("power_io_restore")
        require(pair.factory.io == pair.rebuilt.io, "Bus access order")
        for device in pair.both:
            device.io.clear()
    for active, enabled, source in itertools.product((0, 1), (0, 1), (0, 1, 2, 255)):
        for device in pair.both:
            device.write(controller("rc_enabled"), "B3xB", active, source)
        pair.call("rc_timer_enable", enabled)
    require(pair.factory.io == pair.rebuilt.io, "RC register accesses")
    return pair.results()
