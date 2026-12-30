"""Run the configured SI tasks through creation, lookup and teardown."""

from collections import Counter

from addresses import at, field, size
from board import controller, packet
from kernel import LOCK_DEPTH, READY, RUNNING, SCHEDULER
from led import Lights
from machine import require
from memory import PAGE, POOL, STACKS, TABLE, VALID, Stacks
from test_diff_memory import MemoryPair

TASK_WINDOWS = ((at("heap_end"), 12), (SCHEDULER, 52), (at("mailboxes"), 8),
                (READY, 268), (at("free_list"), 8), (STACKS, size("Stacks")),
                (0x2CC00, 0x3380), (0x28000, 0x3F00))
# Each name with its factory address.
TASK_NAMES = (
    (b"app_core", 0x1E1488F, "core_name"),
    (b"sys_event", 0x1E163EA, "event_name"),
    (b"btctrler", 0x1E1645E, "controller_name"),
    (b"btstack", 0x1E1486C, "stack_name"),
    (b"systimer", 0x1E14898, "timer_name"),
    (b"usb_msd", 0x1E146DC, "usb_msd_name"),
    (b"user_main", 0x1E148AA, "user_name"),
    (b"btmainstack", 0x1E1499C, "bt_main_name"),
    (b"dw_update", 0x1E148D2, "update_name"),
)
NAMES = tuple(name for name, _, _ in TASK_NAMES)
NAME = 0x7200
HANDLE = NAME + 32


def boot(elf, app, model=Stacks, *, pair_type=MemoryPair):
    pair = pair_type(elf, app, (*TASK_WINDOWS, (NAME, 256)), model)
    for machine in pair.both:
        machine.start_stacks()
    pair.call("mailbox_init")
    return pair


def test_tasks(elf, app):
    pair = boot(elf, app)
    # Before the first task is published the retry sees the same empty
    # slot. SI resolves the empty string at the name offset in low RAM.
    for nested in (False, True):
        if nested:
            pair.call("local_irq_disable")
        for cpu in pair.both:
            require(cpu.read(RUNNING, "I") == (0,) and cpu.load(8, 1) == b"\0",
                    "Task already active before launch")
        require(pair.call("os_current_task", result=True) == 8,
                "Early task name address")
        if nested:
            require(pair.factory.read(LOCK_DEPTH, "I") == (1,), "Lost caller's interrupt lock")
            pair.call("local_irq_enable")

    def lookup(expected):
        # The SDK resolves the name directly from the running task's TCB.
        saved, = pair.factory.read(RUNNING, "I")
        for machine in pair.both:
            machine.write(RUNNING, "I", NAME - field("Task.name"))
        pair.call("os_current_task", result=expected)
        for machine in pair.both:
            machine.write(RUNNING, "I", saved)

    names = {}
    for i, (name, _, symbol) in enumerate(TASK_NAMES):
        for machine in pair.both:
            machine.write(NAME, "16s", name)
        canonical = pair.address(symbol)
        lookup(canonical)
        for machine, pointer in zip(pair.both, canonical, strict=True):
            require(machine.load(pointer, len(name) + 1) == name + b"\0", "Canonical task name")
        require(not pair.call("task_create", 0x1DF0000 + 2 * i, 0, NAME,
                              result=True), "Task launch status")
        task = pair.call("xTaskGetHandle", NAME, result=True)
        queue = pair.call("mailbox_find", task, result=True)
        require(bool(queue) == (name not in (b"sys_event", b"systimer")), "Task mailbox")
        names[task] = canonical
        active, = pair.factory.read(RUNNING, "I")
        pair.call("os_current_task", result=names[active])
    for machine in pair.both:
        machine.write(NAME, "16s", b"another-thread")
    lookup(pair.address(NAME))
    pair.call("xTaskCreate", 0x1DF0400, NAME, 512, 0, 255, HANDLE, result=True)
    task, = pair.factory.read(HANDLE, "I")
    require(pair.factory.load(task + field("Task.name"), 12) == b"another-thr\0", "Task truncation")
    require(pair.factory.read(task + field("Task.priority"), "I") == (7,), "Priority cap")
    for name in (b"not-alive", *reversed(NAMES), b"another-thr"):
        for machine in pair.both:
            machine.write(NAME, "16s", name)
        pair.call("os_task_del", NAME, budget=20000)

    # Each ownership mode controls which allocations the idle task reclaims.
    # Allocate both resources so we can check that borrowed storage survives.
    for mode in (0, 1, 2):
        available, = pair.factory.read(at("heap_available"), "I")
        used, = pair.factory.read(at("stacks", "used"), "B")
        base = pair.call("pvPortVMallocStack", 4 * PAGE, result=True)
        task = pair.call("pvPortMalloc", size("Task"), result=True)
        for machine in pair.both:
            machine.write(task + field("Task.stack"), "I", base)
            machine.write(task + field("Task.allocation"), "B", mode)
        pair.call("task_release", task)
        require(pair.factory.read(at("stacks", "used"), "B") == (used + (mode != 0),),
                "Stack ownership")
        require((pair.factory.read(at("heap_available"), "I") == (available,)) == (mode != 2),
                "Control block ownership")
        if mode:
            pair.call("vPortVFreeStack", base)
        if mode == 2:
            pair.call("vPortFree", task)
    # The board creates caller-owned queues. Exercise both ownership
    # policies of vQueueDelete on a real heap-backed semaphore, handing
    # over the allocation explicitly in the dynamic case.
    for dynamic in (False, True):
        available, = pair.factory.read(at("heap_available"), "I")
        sem = pair.call("pvPortMalloc", size("Queue"), result=True)
        require(sem, "Allocate semaphore")
        pair.call("os_sem_create", sem, 2)
        for machine in pair.both:
            require(machine.read(sem + field("Queue.is_static"), "B") == (1,),
                    "Caller-owned semaphore")
            if dynamic:
                machine.write(sem + field("Queue.is_static"), "B", 0)
        pair.call("vQueueDelete", sem)
        if not dynamic:
            require(pair.factory.read(sem + field("Queue.type"), "B") == (0,),
                    "Cleared queue type")
            require(pair.factory.read(at("heap_available"), "I") ==
                    (available - size("Queue") - 8,), "Borrowed storage")
            pair.call("vPortFree", sem)
        require(pair.factory.read(at("heap_available"), "I") == (available,),
                "Queue storage reclaimed")

    # Both task_kill callers discard the SDK status. Check the
    # task registry after deletion, including a repeated stop request.
    counts, coverage = pair.results()
    pair = boot(elf, app)
    for index, name in enumerate((b"sys_event", b"usb_msd", b"dw_update")):
        for machine in pair.both:
            machine.write(NAME, "16s", name)
        pair.call("task_create", 0x1DF0000 + 2 * index, 0, NAME)
        if name == b"sys_event":
            continue
        require(pair.call("xTaskGetHandle", NAME, result=True), "Worker missing")
        for _ in range(2):
            pair.call("task_kill", NAME, budget=20000)
            require(not pair.call("xTaskGetHandle", NAME, result=True), "Worker still active")
    # The name travels on the caller's stack. A zero capacity suppresses
    # mailbox creation even when bypassing the task table.
    for capacity in (0, 96):
        for machine in pair.both:
            machine.write(NAME, "16s", b"test_worker")
        require(not pair.call("os_task_create", 0x1DF0080, 0, 4, 256, capacity, NAME,
                              result=True, budget=20000), "Spawn status")
        task = pair.call("xTaskGetHandle", NAME, result=True)
        require(task, "Worker name")
        queue = pair.call("mailbox_find", task, result=True)
        require(bool(queue) == bool(capacity), "Spawn mailbox")
        pair.call("task_kill", NAME, budget=20000)
    extra, visited = pair.results()
    counts.update(extra)
    coverage.update(visited)

    # Model stale registry ownership after task removal but before
    # the mailbox is detached. The second lookup must leave another
    # owner's entry linked and balance the interrupt mask.
    pair = boot(elf, app)
    for name in (b"sys_event", b"app_core"):
        for machine in pair.both:
            machine.write(NAME, "16s", name)
        pair.call("task_create", 0x1DF0200, 0, NAME)
    owner, = pair.factory.read(RUNNING, "I")
    task = pair.call("xTaskGetHandle", NAME, result=True)
    queue = pair.call("mailbox_find", task, result=True)
    require(owner and task and owner != task and queue, "Mailbox owner and deleting task")
    key = queue - field("Mailbox.queue") + field("Mailbox.owner")
    for machine in pair.both:
        def reassign(pointer, *_, cpu=machine):
            require(pointer == queue and cpu.read(key, "I") == (task,), "Mailbox key")
            cpu.write(key, "I", owner)
            cpu.events.append(owner)

        machine.observe_call("vQueueDelete", reassign)
    pair.call("os_task_del", NAME, budget=20000)
    for machine in pair.both:
        require(machine.events == [owner] and machine.read(LOCK_DEPTH, "I") == (0,),
                "Stale mailbox interrupt depth")
    require(pair.call("mailbox_find", owner, result=True) == queue and
            not pair.call("mailbox_find", task, result=True), "Mailbox registry mutation")
    extra, visited = pair.results()
    counts.update(extra)
    coverage.update(visited)

    # Refuse just the TCB after reserving four stack pages. The top page
    # already has a physical mapping. The failed call must give it back
    # along with the whole virtual reservation and leave the handle alone.
    pair = boot(elf, app)
    stacks = pair.factory.load(STACKS, size("Stacks"))
    pages = pair.factory.load(POOL, size("PagePool"))
    for machine in pair.both:
        def deny(length, *_, cpu=machine):
            require(length == size("Task") and cpu.read(at("stacks", "used"), "B") == (1,),
                    "TCB allocation")
            tag, = cpu.read(TABLE+6, "H")
            require(tag & VALID, "Missing initial stack frame page")
            cpu.events.append(tag)
            return 0

        machine.hook("pvPortMalloc", deny)
        machine.write(NAME, "16s", b"test_worker")
        machine.write(HANDLE, "I", 0xA5A5A5A5)
    status = pair.call("xTaskCreate", 0x1DF0080, NAME, 128, 0, 4, HANDLE, result=True)
    require(status == 0xFFFFFFFF, "TCB failure status")
    for machine in pair.both:
        tag, = machine.events
        require(machine.read(HANDLE, "I") == (0xA5A5A5A5,) and
                machine.read(RUNNING, "I") == (0,), "Failed task was published")
        require(machine.load(STACKS, size("Stacks")) == stacks and
                machine.load(POOL, size("PagePool")) == pages and
                machine.read(TABLE+6, "H") == (tag & ~VALID,),
                "Stack leaked after TCB allocation failure")
    extra, visited = pair.results()
    counts.update(extra)
    coverage.update(visited)
    return counts, coverage


def test_messages(elf, app):
    pair = boot(elf, app)
    args, message, result, sem = NAME + 16, NAME + 64, NAME + 120, NAME + 128
    callback = 0x1DF0800
    called = [[], []]
    for index, machine in enumerate(pair.both):
        def invoke(first, second, rest, *_, log=called[index], cpu=machine):
            mode = cpu.read(message + 8, "I")[0]
            if mode & 0x400 or mode & 255 > 2:
                log.append((first, *cpu.read(rest, f"{second}I")))
            elif mode & 255 == 2:
                log.append((first, second))
            else:
                log.append((first,))
            if first == 0x5151:
                cpu.write(message + 8, "I", 0x102)
            return sum(log[-1])
        machine.hook(callback, invoke)

    def name(value):
        for device in pair.both:
            device.write(NAME, "16s", value)

    def send(kind, *words, offset=0):
        address = args + offset
        for device in pair.both:
            device.write(address, "I" * len(words), *words)
        return pair.call("os_taskq_post_type", NAME, kind, len(words), address, result=True)

    name(b"app_core")
    pair.call("task_create", 0x1DF0100, 0, NAME)
    # Each word is copied from the caller's byte buffer, even when it
    # begins partway through a naturally aligned word.
    for offset in range(4):
        for i in range(7):
            require(send(0x400000 + i, i, 0, 8, offset=offset) == 0, "Send")
        # Four words remain. The count has to include the header.
        require(send(0x400007, 7, 0, 8, 9, offset=offset) == 21, "No room for header")
        require(send(0x400007, 7, 0, 8, offset=offset) == 0, "Exact fit")
        require(send(0x400008) == 21, "Queue full")
        pair.call("os_taskq_del_type", NAME, 0x400003, result=True, budget=50000)
        pair.call("os_taskq_del_type", NAME, 0x400003, result=True, budget=50000)
        for i in (0, 1, 2, 4, 5, 6, 7):
            pair.call("task_wait", message, result=True)
            require(pair.factory.read(message, "4I") == (0x400000 + i, i, 0, 8), "Retained message")
    for words, vector in (((7,), 0), ((6, 3), 0), ((6, 3), 0x400), ((1, 2, 3, 4), 0)):
        for flags in (0, 0x100, 0x200, 0x300):
            pair.call("os_sem_create", sem, 0)
            pointers = ([result] if flags & 0x100 else []) + ([sem] if flags & 0x200 else [])
            send(0x300000, callback, vector | flags | len(words), *words, *pointers)
            send(0x400007)
            pair.call("task_wait", message, result=True, budget=20000)
            require(called[0] == called[1] and called[0][-1] == words, "Callback argument ABI")
            if flags & 0x100:
                require(pair.factory.read(result, "I") == (sum(words),), "Callback return")
            require(pair.factory.read(sem + field("Queue.count"), "I") ==
                    (int(bool(flags & 0x200)),),
                    "Notify")
    # The original arity selects the result slot. The worker samples the
    # notification flag again after the callback has updated its descriptor.
    pair.call("os_sem_create", sem, 0)
    send(0x300000, callback, 0x301, 0x5151, result, sem)
    send(0x400007)
    pair.call("task_wait", message, result=True, budget=20000)
    require(pair.factory.read(result, "I") == (0x5151,), "Callback result slot")
    require(pair.factory.read(sem + field("Queue.count"), "I") == (0,), "Cleared completion flag")

    # A short descriptor cannot provide the requested result and notification.
    before = len(called[0])
    send(0x300000, callback, 0x301, 3)
    send(0x400007)
    pair.call("task_wait", message, result=True, budget=20000)
    require(len(called[0]) == len(called[1]) == before, "Truncated callback")
    for flush in (False, True):
        pair.call("os_sem_create", sem, 0)
        send(0x300001, callback, 0x301, 3, result, sem)
        if flush:
            pair.call("task_flush")
        else:
            pair.call("os_taskq_del_type", NAME, 0x300001, result=True)
        require(pair.factory.read(result, "i") == (-14,), "Cancelled result")
        require(pair.factory.read(sem + field("Queue.count"), "I") == (1,), "Cancelled notify")

    # The user task, ordinary task messages and the main dispatcher have
    # different receive buffers. Only the posted words may be replaced.
    for length in (8, 13, 32):
        payload = tuple(range(1, length))
        require(send(0x400003, *payload) == 0, "Fill task inbox")
        for device in pair.both:
            device.store(message, b"\xa5" * (4 * (length + 1)))
        pair.call("task_wait", message, result=True, budget=50000)
        expected = (0x400003, *payload, 0xA5A5A5A5)
        require(pair.factory.read(message, f"{length + 1}I") == expected, "Inbox boundary")

    # Model a cancelled wait at the RTOS boundary. The SI scheduler
    # clears this flag but never sets it on its own. Even an infinite
    # wait must consume a pending abort without changing the inbox.
    task, = pair.factory.read(RUNNING, "I")
    inbox = pair.factory.load(message, 132)
    for device in pair.both:
        device.write(task + field("Task.delay_aborted"), "B", 1)
    require(pair.call("task_wait", message, result=True) == 22, "Cancelled wait")
    for device in pair.both:
        require(device.read(task + field("Task.delay_aborted"), "B") == (0,) and
                device.load(message, 132) == inbox,
                "Wait cancellation flag or inbox")
    require(send(0x400004) == 0 and pair.call("task_wait", message, result=True) == 13
            and pair.factory.read(message, "I") == (0x400004,), "Receive after cancellation")

    name(b"sys_event")
    pair.call("task_create", 0x1DF0200, 0, NAME)
    require(send(0x400000) == 4, "No queue")
    name(b"not-alive")
    require(send(0x400000) == 14, "No task")
    pair.call("os_taskq_del_type", NAME, 0x400000, result=True)

    # Creation truncates a twelve-byte name. A lookup does not.
    name(b"test_worker2")
    require(pair.call("os_task_create", 0x1DF0300, 0, 4, 256, 96, NAME, result=True,
                      budget=20000) == 0, "Create worker with a long name")
    require(send(0x400000) == 14, "Untruncated name selected a task")
    name(b"test_worker")
    require(send(0x400000) == 0, "Stored name did not reach worker")
    return pair.results()


def test_connect(elf, app):
    factory = Lights(app=app, queue_events=True)
    rebuilt = Lights(elf=elf, queue_events=True)
    counts = Counter()
    length = size("Queue") + 768
    for device in (factory, rebuilt):
        device.start()
    for group, action, kind in ((1, 1, 0x400007), (2, 1, 0x400007),
                                (4, 1, 0x400004), (4, 2, 0x400004)):
        states = []
        for device in (factory, rebuilt):
            device.write(controller("pending_mode"), "I", 0)
            reply = device.transaction(packet(0x20, bytes([group, action])))
            queue = device.load(device.mailbox, length)
            delivered = device.take_event()
            require(delivered == kind, f"Wrong event for group {group}")
            states.append((reply, queue, device.load(device.mailbox, length)))
        require(states[0] == states[1], "SPI to task queue")
        counts["SPI to btmainstack"] += 1
    return counts, factory.coverage()
