"""Power manager registration, vetoes and ordered callback dispatch."""

import itertools

from context import JIFFIES
from diff_memory import MemoryPair
from kernel import DEADLINE, SCHEDULER, SCHEDULER_WINDOWS, SUSPENDED, YIELD, seed_scheduler
from machine import require
from sleep import CLIENT, POWER, SYSTEM, TIMERS, USB_IDLE, Sleep


def compare(elf, app):
    pair = MemoryPair(elf, app, (*SCHEDULER_WINDOWS, (POWER, 360), (CLIENT, 13), (JIFFIES, 4)), Sleep)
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
        usec = pair.call("power_timeout", 0x1E0D9C0, SYSTEM, result=True)
        permitted = (usb & 1) and not timer and not pending
        expected = (0xFFFFFFFE if forever else 270000) if permitted else 0
        require(usec == expected, "USB or high timer veto")
        require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "Watchdog writes")
        if usec:
            pair.call("power_suspend", 0x1E0DBE8, SYSTEM, usec)
            pair.call("power_resume", 0x1E0E03C, usec)
    return pair.results()


def compare_clients(elf, app):
    first, ops, timeout = 0x18800, 0x18C00, 0x1DF1000
    pair = MemoryPair(elf, app, ((POWER, 360), (first, 96)), Sleep)
    for device in pair.both:
        device.write(SYSTEM, "2I", SYSTEM, SYSTEM)
        for i in range(4):
            device.write(ops + 36 * i, "9I", 0, timeout, timeout + 2, timeout + 4, timeout + 6,
                         0, 0, 0, 0)
        for i in range(4):
            def callback(context, usec, *_, index=i, board=device):
                board.events.append((index, context, usec if index >= 2 else None))
                return (8000, 5000, 0, 1000)[context] if index == 0 else None
            device.hook(timeout + 2 * i, callback)
    for i, expected in enumerate((0, 0, 8000, 5000, 0, 0)):
        # First omit the operations table, then supply an empty table.
        table = (0, ops + 144, ops, ops + 36, ops + 72, ops + 108)[i]
        for device in pair.both:
            device.write(first + 16 * i + 8, "2I", max(i - 2, 0), table)
        pair.call("list_add_tail", 0x1E0E274, first + 16 * i, SYSTEM)
        usec = pair.call("power_timeout", 0x1E0D9C0, SYSTEM, result=True)
        require(usec == expected and pair.factory.events == pair.rebuilt.events, "Timeout minimum")
    pair.call("power_suspend", 0x1E0DBE8, SYSTEM, 777)
    require(pair.factory.events == pair.rebuilt.events ==
            [(phase, index, None if phase == 1 else 777)
             for phase in (1, 2) for index in range(4)], "Suspend order")
    # Resume is mandatory for clients with an operations table.
    for device in pair.both:
        device.write(first + 28, "I", 0)
        device.write(POWER + 44, "B", 1)
    pair.call("power_resume", 0x1E0E03C, 653)
    require(pair.factory.events == pair.rebuilt.events ==
            [(3, i, 653) for i in range(4)], "Resume order")
    return pair.results()


def compare_peripherals(elf, app):
    import random
    from sleep import Peripherals, peripheral_registers

    rng = random.Random(0x1E0DC1E)
    pair = MemoryPair(elf, app, ((POWER, 360),), Peripherals)
    for _ in range(16):
        registers = {a: rng.getrandbits(32) for a in peripheral_registers()}
        for device in pair.both:
            device.regs.update(registers)
        pair.call("power_io_save", 0x1E0DC1E)
        for device in pair.both:
            require(device.read(POWER + 68, "37I") == tuple(registers.values()), "Retained settings")
            for address in registers:
                device.regs[address] = 0
        pair.call("power_io_restore", 0x1E0DEF8)
        require(pair.factory.io == pair.rebuilt.io, "Bus access order")
        for device in pair.both:
            device.io.clear()
    for active, enabled, source in itertools.product((0, 1), (0, 1), (0, 1, 2, 255)):
        for device in pair.both:
            device.write(0x7310 + 540, "B3xB", active, source)
        pair.call("rc_timer_enable", 0x1E0CD22, enabled)
    require(pair.factory.io == pair.rebuilt.io, "RC register accesses")
    return pair.results()
