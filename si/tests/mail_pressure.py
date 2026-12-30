"""Contend for the BR23 controller mailbox across a scheduler tick rollover."""

from collections import deque

from addresses import field, size
from context import ELAPSED, JIFFIES, TASK_ENTRY
from idle import NAME, Startup
from kernel import DEADLINE, LOCK_DEPTH, MAX, READY, RUNNING, SCHEDULER, STORAGE, TICKS, WRAPS
from machine import require
from memory import BASE, PAGE, POOL_WINDOWS
from test_diff_kernel import KernelPair

LINK_EVENT = 0x400001
ROLE_CHANGE, RECEIVED = 4, 5
FULL, DELIVERED = 21, 13


def compare(elf, app):
    # The harness supplies task entry boundaries. The scheduler creates
    # each task's stack, switches it on SWI and resumes its actual calls.
    pair = KernelPair(elf, app, ((SCHEDULER, 52), (READY, 268), (STORAGE, 64),
                                (ELAPSED, 4), (JIFFIES, 4)), Startup)
    for cpu in pair.both:
        cpu.start_stacks()
    pair.call("mailbox_init")
    tasks = []
    for i, name in enumerate((b"btctrler", b"systimer", b"sys_event")):
        argument = NAME+16*i
        entry = TASK_ENTRY+2*i
        for cpu in pair.both:
            cpu.write(argument, "12s", name)
        pair.call("task_create", entry, 0, argument)
        task = pair.call("xTaskGetHandle", argument, result=True)
        require(task, "Missing scheduled mailbox task")
        for cpu in pair.both:
            cpu.track_task(entry, task)
        tasks.append(task)
        pair.windows += ((task, size("Task")),)
        pair.follow_task(task)

    receiver, second, first = tasks
    queue = pair.call("mailbox_find", receiver, result=True)
    pair.windows += ((queue, size("Queue")+512),)
    for cpu in pair.both:
        require(cpu.start(scheduler=True) == first, "Initial event task")
        # Set the three clocks to the same uptime with no delayed tasks.
        cpu.write(TICKS, "I", MAX-2)
        cpu.write(ELAPSED, "I", MAX-2)
        cpu.write(JIFFIES, "I", 7)
    pair.check("Controller pressure startup")
    original = pair.factory
    messages = deque()

    def run(expected, name, *args, status=None):
        # A name without arguments describes the scheduler tick that runs instead.
        for cpu in pair.both:
            active = cpu.invoke(name, *args) if args else cpu.tick()
            require(active == expected, f"{name} resumed a different task")
            if status is not None:
                require(cpu.cpu.r[0] == status, f"{name} result")
            base, = cpu.read(active + field("Task.stack"), "I")
            require(cpu.read(base+PAGE, "I") == (0x5A5A5A5A,), "Active task guard")
            require(cpu.read(LOCK_DEPTH, "I") == (0,), "Controller mailbox lock")
        pair.check(name)
        head, end, write, last = original.read(queue, "4I")
        used, capacity, width = original.read(queue + field("Queue.count"), "3I")
        require((head, end, capacity, width) ==
                (queue+size("Queue"), queue+size("Queue")+512, 128, 4),
                "Controller queue storage")
        require(used == sum(map(len, messages)) and
                write-head == (last-head+4*(used+1)) % 512, "Controller queue occupancy")

    def send(resumed, record, *, accepted=False, status=None):
        if accepted:
            messages.append(record)
            status = 0
        run(resumed, "controller_post_link", record[1], len(record)-2, *record[2:], status=status)

    def receive():
        expected = messages.popleft()
        run(receiver, "task_wait", STORAGE, status=DELIVERED)
        require(original.read(STORAGE, f"{len(expected)}I") == expected, "Controller FIFO order")

    # The link pointer is opaque to the mailbox. Two different origins
    # make loss or duplication observable while the ring wraps.
    a, b = 0x18000, 0x18400
    for i in range(40):
        send(first, (LINK_EVENT, a if i & 1 else b, RECEIVED), accepted=True)
    for role in (0, 1):
        send(first, (LINK_EVENT, b, ROLE_CHANGE, role), accepted=True)

    before = original.load(queue, size("Queue")+512)
    run(first, "os_taskq_post_type", NAME, 255, 0, 0, status=FULL)
    require(original.load(queue, size("Queue")+512) == before, "Full mailbox changed")
    long_event = (LINK_EVENT, a, ROLE_CHANGE, 1)
    short_event = (LINK_EVENT, b, RECEIVED)
    attempts = {cpu: {first: [], second: []} for cpu in pair.both}

    def observe(cpu, destination, kind, count, data):
        sender, = cpu.read(RUNNING, "I")
        if sender == receiver:
            return
        require(destination == cpu.symbols["controller_name"],
                "Wrong controller mailbox")
        require(cpu.tops[sender]-data == 48, "Sender's preserved argument frame")
        now, = cpu.read(TICKS, "I")
        attempts[cpu][sender].append((now, (kind, *cpu.read(data, f"{count}I"))))

    for cpu in pair.both:
        cpu.observe_call(cpu.symbols["os_taskq_post_type"], lambda *a, c=cpu: observe(c, *a))
    send(second, long_event)
    send(receiver, short_event)
    run(receiver, "Before retry")
    run(receiver, "Full at UINT32_MAX")
    require(original.read(TICKS, "I") == (MAX,), "First retry at tick rollover")
    receive()
    run(receiver, "Tick wrap")
    require(original.read(WRAPS, "I") == (1,) and original.read(DEADLINE, "I") == (1,),
            "Delayed senders did not move to the active timer list")

    # Three free words allow the second sender to pass the first. The
    # other call remains on its original stack through another two retries.
    messages.append(short_event)
    run(second, "Short event accepted", status=0)
    run(receiver, "os_time_dly", 17)
    receive()
    run(receiver, "Before long retry")
    run(receiver, "Only three words free")
    receive()
    run(receiver, "Six words free")
    messages.append(long_event)
    run(first, "Long event accepted", status=0)
    for log in attempts.values():
        require(log[first] == [(tick, long_event) for tick in (MAX-2, MAX, 1, 3, 5)] and
                log[second] == [(tick, short_event) for tick in (MAX-2, MAX, 1)],
                "Mailbox retry times and arguments")
    run(receiver, "os_time_dly", 1)

    # The controller cannot wait on its own full mailbox. A rejected
    # write must leave the remaining tail available to the reader.
    before = original.load(queue, size("Queue")+512)
    send(receiver, short_event, status=FULL)
    require(original.load(queue, size("Queue")+512) == before, "Partial self post")
    while messages:
        receive()
    run(first, "Controller drained")

    # Cancel a message after the receiver has peeked at its header and
    # before it can drain the record with interrupts masked.
    send(first, short_event, accepted=True)
    run(receiver, "os_time_dly", 1)
    for machine in pair.both:
        cpu = machine.cpu
        cpu.set_reg("rets", cpu.pc)
        cpu.set_reg(0, STORAGE)
        cpu.pc = machine.symbols["task_wait"]
        peek = machine.symbols["xQueueGenericReceive"]
        stops = (peek, peek + 0x2000000)
        for address in stops:
            cpu.add_breakpoint(address)
        require(machine.resume(cpu.pc, 5000, stops) in stops, "Mailbox peek")
        for address in stops:
            cpu.del_breakpoint(address)
        after = cpu.get_reg("rets")
        cpu.add_breakpoint(after)
        require(machine.resume(cpu.pc, 5000, (after,)) == after and cpu.r[0] == 1,
                "Mailbox peek succeeded")
        cpu.del_breakpoint(after)
    run(first, "Preempt after peek")
    messages.popleft()
    run(first, "os_taskq_del_type", NAME, LINK_EVENT, status=0)
    for machine in pair.both:
        require(machine.invoke("os_time_dly", 1, allow_idle=True) is None,
                "Receiver must wait again after cancellation")
    pair.check("Recheck cancelled message")
    run(first, "Wake sender after cancellation")
    send(first, long_event, accepted=True)
    messages.popleft()
    run(receiver, "os_time_dly", 1, status=DELIVERED)
    require(original.read(STORAGE, "4I") == long_event, "Replacement message")

    # Deleting the receiver while it is blocked must remove it from
    # both wait lists before releasing its stack and mailbox.
    for machine in pair.both:
        require(machine.invoke("task_wait", STORAGE, allow_idle=True) is None,
                "Receiver must block on empty mailbox")
    pair.check("Waiting for controller event")
    # The pages can be unmapped during teardown. Keep comparing the
    # same physical bytes as well as the resulting page table.
    windows = list(POOL_WINDOWS)
    for start, length in pair.windows:
        if BASE <= start < BASE + 0x30000:
            windows.extend(original.spans(start, length))
        else:
            windows.append((start, length))
    pair.windows = windows
    run(first, "Sender wakes before task removal")
    require(original.read(queue + field("Queue.receivers.count"), "I") == (1,),
            "Missing mailbox waiter")
    for machine in pair.both:
        require(machine.invoke("os_task_del", NAME) == first,
                "Delete waiting controller")
    pair.check("Delete waiting controller")
    for machine in pair.both:
        require(machine.invoke("xTaskGetHandle", NAME) == first and
                not machine.cpu.r[0],
                "Deleted controller still present")
    pair.check("Controller absent")
    return pair.results()
