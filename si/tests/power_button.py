"""Home input and the active-low wake line on the running SI application."""

from addresses import field
from board import PORTS, controller, packet
from board_io import WAKE_SAMPLES
from flash import SFC
from kernel import RUNNING
from machine import require
from power_cycle import SupplyOff
from sleep import PMU_CONTROL
from test_diff_dongle import compare_state
from wakeup import check_board_wake

USER, MAIN = b"user_main", b"btmainstack"
START, TICK, STOP, POWER_OFF = 0x400001, 0x400003, 0x400007, 0x40000A
PA15 = 1 << 15


def observe_queues(cpu):
    events = []

    def current():
        task, = cpu.read(RUNNING, "I")
        require(cpu.read(task + field("Task.priority"), "I") == (5,), "User and main task priority")
        return cpu.load(task + field("Task.name"), 12).split(b"\0")[0]

    def post(name, command, count, _):
        require(not count, "Expected a task notification without arguments")
        if command == POWER_OFF:
            require(cpu.read(controller("wake_delay"), "H") == (80,),
                    "Power-off delay before dispatch")
        events.append(("post", current(), cpu.load(name, 12).split(b"\0")[0], command))

    def dequeue(queue, *_):
        # Observe the actual FIFO head before xQueueReceiveFromISR advances it.
        head, end, _, last = cpu.read(queue, "4I")
        count, capacity, width = cpu.read(queue + field("Queue.count"), "3I")
        require((capacity, width) == (192, 4), "User and main task mailbox")
        header, = cpu.read(head if last+width == end else last+width, "I")
        require(not header & 255, "Unexpected message arguments")
        events.append(("take", current(), count, header >> 8))

    cpu.observe_call("os_taskq_post_type", post)
    cpu.observe_call("xQueueReceiveFromISR", dequeue)
    cpu.observe_call("shutdown_signal",
                     lambda *_: events.append(("signal", current())))
    cpu.observe_call("shutdown_power_off",
                     lambda *_: events.append(("off", current())))
    return events


def power_cut(cpu):
    try:
        cpu.next_frame()
    except SupplyOff:
        pass
    else:
        raise AssertionError("Input service repeated after shutdown")
    require(cpu.requests == 1 and cpu.read(controller("stopping"), "B") == (1,), "Stop latch")
    require(cpu.regs[PMU_CONTROL] & 0x4010 == 0x10 and not cpu.regs[SFC] & 1, "Flash isolated")
    require(cpu.events[-1] == ("clear", 0x1E1900, 244), "Analog shutdown")
    p33 = cpu.p33.regs
    require(p33[0x0F] == 0 and p33[0xAF] == p33[0x92] == 255, "Flash and wake latches")
    require(not (p33[0x8099] | p33[0x809A]) & 1, "RTC trigger low")
    check_board_wake(cpu, False)


def compare_button(original, rebuilt, pointers):
    pair = original, rebuilt
    saved = original.contents()
    events = [observe_queues(cpu) for cpu in pair]
    for cpu in pair:
        cpu.shutdown_ports()

    for frame in range(22):
        # Main's CompanionOutput carries Home at bit 27. Release it
        # before the independent 18 low samples on PA15.
        pressed = frame < 2
        sample = bytes((67, 127, 127, 127, 127)) + (pressed << 27).to_bytes(4, "little") + bytes(15)
        request = packet(0x24, sample)
        for cpu, log in zip(pair, events, strict=True):
            log.clear()
            if 3 <= frame <= 20:
                cpu.regs[PORTS[0]] &= ~PA15
            else:
                cpu.regs[PORTS[0]] |= PA15
        require(original.transaction(request) == rebuilt.transaction(request), "Main button sample")
        if frame == 21:
            for cpu in pair:
                power_cut(cpu)
        else:
            outputs = original.next_frame()
            require(outputs == rebuilt.next_frame() and [kind for kind, _ in outputs] == ["led"],
                    "Input and LED service")
            require(original.read(controller("buttons"), "I") == (pressed << 16,),
                    "Home button mapping")
            require(original.read(controller("home_ticks"), "H") == (frame+1 if pressed else 0,),
                    "Home hold")
            require(original.read(controller("wake_delay"), "H") == (81 if frame == 20 else 0,),
                    "Wake delay")
            require(original.read(controller("pending_mode"), "I") == (7 if frame == 20 else 0,),
                    "Wake mode")
        for cpu in pair:
            count = frame-2 if 3 <= frame < 20 else 0
            require(cpu.read(WAKE_SAMPLES, "B") == (count,), "Consecutive low PA15 samples")
        compare_state(original, rebuilt, pointers)
        require(events[0] == events[1], "Task notification order")
        if frame == 20:
            # The earlier start request remains ahead of the off request.
            require(events[0] == [("post", USER, MAIN, POWER_OFF), ("post", USER, USER, TICK),
                                  ("take", MAIN, 2, START), ("take", USER, 1, TICK),
                                  ("take", MAIN, 1, POWER_OFF)], "Power button mailbox order")
    require(events[0] == [("post", USER, USER, TICK), ("take", USER, 1, TICK),
                          ("signal", MAIN), ("post", USER, USER, STOP), ("take", USER, 1, STOP),
                          ("off", MAIN)], "Stop message before power loss")
    require(original.contents() == rebuilt.contents() == saved, "Shutdown changed NOR")
    print("Home over SPI, 18 low PA15 samples, mailbox order and first PMU power-off match")
