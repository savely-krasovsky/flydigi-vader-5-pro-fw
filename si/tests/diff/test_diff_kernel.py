"""Execute the two kernels independently. Check the same RAM after each call."""

import itertools
import random
from collections import Counter

from addresses import at, field, size
from kernel import (ITEMS, LIST, LOCK_DEPTH, MAX, PENDING_READY, QUEUE, RUNNING,
                    SCHEDULER_WINDOWS, STORAGE, TICKS, TIMER, WRAPS, empty, members, seed_scheduler,
                    switch)
from machine import Machine, require
from pointers import LinkedAddress, PointerBindings, moved_pointers, physical

ABORTED = field("Task.delay_aborted")
COUNT = field("Queue.count")
READ_LOCK = field("Queue.read_lock")
SENDERS, RECEIVERS = field("Queue.senders"), field("Queue.receivers")


class KernelPair:
    def __init__(self, elf, app, windows, model=Machine):
        self.factory = model(app=app)
        self.rebuilt = model(elf=elf)
        self.both = self.factory, self.rebuilt
        self.factory.count_calls("local_irq_disable", "local_irq_enable")
        self.rebuilt.count_calls("local_irq_disable", "local_irq_enable", "board_set_motors")
        self.pointer_bindings = PointerBindings()
        self.counts = Counter()
        self.windows = (*windows, (LOCK_DEPTH, 4))
        self.tasks = set()
        self.pool_snapshots = {}

    def address(self, name):
        """Where a symbol, or an Address, is in each of the two images."""
        return LinkedAddress(*(machine.at(name) for machine in self.both))

    def bind_pointer(self, field, name):
        """Translate only a complete pointer at this particular RAM field."""
        target = name if isinstance(name, LinkedAddress) else self.address(name)
        if target.original != target.linked:
            self.pointer_bindings.bind(self.factory.at(field), *target)
        return target

    def call(self, name, *args, stage=None, result=False, budget=5000):
        """Call the same function in both images. A stage is the address where
        the factory code starts what is a function only in this image."""
        def arguments(side):
            return (arg[side] if isinstance(arg, LinkedAddress) else arg for arg in args)

        left = self.factory.call(name if stage is None else stage, *arguments(0), budget=budget)
        right = self.rebuilt.call(name, *arguments(1), budget=budget)
        if isinstance(result, LinkedAddress):
            require((left, right) == result, f"{name}{args}: {(left, right)} != {result}")
        elif result:
            require(right in (left, self.moved(left)), f"{name}{args}: {left} != {right}")
        self.check(name)
        return self.named_pointer(left, right) if result else left

    def read_pointer(self, address):
        """Read a pointer that a later call can use in both images."""
        left, = self.factory.read(address, "I")
        right, = self.rebuilt.read(address, "I")
        require(right in (left, self.moved(left)), f"Pointer at {address:#x}: {left} != {right}")
        return self.named_pointer(left, right)

    def named_pointer(self, left, right):
        """Keep the symbol on a pointer that changed with its containing object."""
        if left != right and self.factory.image:
            target = physical(left)
            location = self.factory.image.object_at(target)
            if location:
                symbol, offset = location
                address = at(symbol) + offset + (left - target)
                if symbol in self.rebuilt.symbols and self.rebuilt.at(address) == right:
                    return address
        return left

    def follow_task(self, task):
        """Expect a saved stack pointer that depends on the frames of each image."""
        self.tasks |= {task, self.factory.physical(task)}

    def moved(self, address):
        """What a pointer of the factory image to state is in this image."""
        return self.rebuilt.image.moved(address) if self.rebuilt.image else address

    def snapshot(self, cpu, address, size):
        data = cpu.load(address, size)
        start = cpu.at(address)
        for task in self.tasks:
            offset = task + field("Task.stack_pointer") - start
            if 0 <= offset <= size - 4:
                data = data[:offset] + bytes(4) + data[offset+4:]
        return data

    def compare_pool(self, name, start, length, *, translate=None, retained=None):
        """A short packet can overwrite only part of an old list link.
        Its padding must retain exactly the last checked bytes in each image."""
        before, after = (cpu.load(start, length) for cpu in self.both)
        address = self.factory.at(start)
        # Keep unmodified bytes for the next call, including the parts of a
        # header left behind when a new packet overwrites its guard.
        expected = translate(self.rebuilt, before) if translate else before
        expected = self.pointer_bindings.expected(address, expected)
        if expected != after:
            expected = moved_pointers(address, expected, after, self.moved)
        if expected != after:
            previous = self.pool_snapshots.get((address, length))
            for offset, (wanted, actual) in enumerate(zip(expected, after, strict=True)):
                if wanted != actual:
                    mask = retained(before, offset) if retained else 0xff
                    require(previous and before[offset] == previous[0][offset] & mask and
                            actual == previous[1][offset] & mask, f"{name} pool at {address+offset:#x}")
        self.pool_snapshots[address, length] = before, after

    def check(self, name):
        self.check_locks(name)
        a = self.factory.cpu
        b = self.rebuilt.cpu
        require(a.get_reg("icfg") == b.get_reg("icfg"), f"{name}: interrupt mask")
        require(a.get_reg("swi_pending") == b.get_reg("swi_pending"), f"{name}: SWI")
        for start, size in self.windows:
            start, linked = start if isinstance(start, LinkedAddress) else (start, start)
            before = self.snapshot(self.factory, start, size)
            after = self.snapshot(self.rebuilt, linked, size)
            start = self.factory.at(start)
            before = self.pointer_bindings.expected(start, before)
            if before != after:
                before = moved_pointers(start, before, after, self.moved)
            if before != after:
                offset = next(i for i in range(size) if before[i] != after[i])
                raise AssertionError(f"{name} RAM at {start+offset:#x}: "
                                     f"{before[offset]} != {after[offset]}")
        self.counts[name] += 1

    def check_locks(self, name):
        """Without this a lock could go and no result would change, because no
        interrupt arrives in the wrong place. This image takes one more lock
        so Main cannot read one old motor level and one new one."""
        locks, unlocks = self.factory.take_calls()
        own_locks, own_unlocks, motors = self.rebuilt.take_calls()
        require((own_locks - motors, own_unlocks - motors) == (locks, unlocks),
                f"{name}: {own_locks} locks and {own_unlocks} unlocks, {motors} of them for "
                f"the motors, not {locks} and {unlocks}")

    def results(self):
        return self.counts, self.factory.coverage()


def test_kernel(elf, app):
    pair = KernelPair(elf, app, ((LIST - 16, 1024),))
    rng = random.Random(0x2152)
    for n in range(1, 17):
        # Reuse the records with nonzero padding and stale list pointers.
        initial = rng.randbytes(1024)
        for machine in pair.both:
            machine.cpu.poke(LIST - 16, initial)
        pair.call("vListInitialise", LIST)
        keys = [rng.choice((0, 1, 2, 3, 0x80000000, 0xFFFFFFFF)) for _ in range(n)]
        for i, key in enumerate(keys):
            node = ITEMS + size("TaskNode") * i
            for machine in pair.both:
                machine.write(node, "I", key)
                machine.write(node + field("TaskNode.task"), "I", i)
            pair.call("vListInsert", LIST, node)
        expected = sorted(range(n), key=keys.__getitem__)
        require(list(members(pair.factory, LIST)) == expected, "Delay list ordering")
        # Append and remove at and around the round-robin cursor.
        for machine in pair.both:
            machine.write(LIST + field("TaskList.cursor"), "I", ITEMS + size("TaskNode") * (n // 2))
        for i in range(n, n + 3):
            pair.call("vListInsertEnd", LIST, ITEMS + size("TaskNode") * i)
        nodes = list(range(n + 3))
        rng.shuffle(nodes)
        while nodes:
            pair.call("uxListRemove", ITEMS + size("TaskNode") * nodes.pop(), result=True)
            list(members(pair.factory, LIST))

    for count, width in itertools.product((1, 2, 8, 255), (0, 1, 4, 23)):
        data = rng.randbytes(96)
        for machine in pair.both:
            machine.cpu.poke(QUEUE - 8, data)
        kind = 2 if not width else 0
        # The tag ignores storage for a counter. FreeRTOS requires NULL.
        storage = STORAGE if width else LinkedAddress(STORAGE, 0)
        pair.call("xQueueGenericCreateStatic", count, width, storage, QUEUE, kind, result=True)
    # Queue inspection and list removal often run under a caller's lock.
    # Only the outermost exit may restore interrupts.
    for count in (0, 1, 2, 254, 255, 256, 0xFFFFFFFF):
        pair.call("os_sem_create", QUEUE, count)
        pair.call("local_irq_disable")
        mask = pair.factory.cpu.get_reg("icfg")
        pair.call("vListInsertEnd", LIST, ITEMS)
        pair.call("uxListRemove", ITEMS, result=True)
        require(pair.call("uxQueueMessagesWaiting", QUEUE, result=True) == count, "Semaphore count")
        require(pair.call("prvIsQueueEmpty", QUEUE, result=True) == (not count),
                "Semaphore empty")
        require(pair.factory.read(LOCK_DEPTH, "I") == (1,) and
                pair.factory.cpu.get_reg("icfg") == mask, "Outer interrupt mask")
        pair.call("local_irq_enable")
    # CLI and STI change only the global enable bit. The counter wraps
    # as an unsigned word, including an unlock entered at depth zero.
    for flags, depth in itertools.product((0x100, 0x208, 0x300),
                                          (0, 1, 2, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF)):
        for machine in pair.both:
            machine.cpu.set_reg("icfg", flags)
            machine.write(LOCK_DEPTH, "I", depth)
        pair.call("local_irq_disable")
        masked = flags & ~0x200
        require(pair.factory.read(LOCK_DEPTH, "I") == ((depth + 1) & 0xFFFFFFFF,)
                and pair.factory.cpu.get_reg("icfg") == masked, "IRQ lock")
        pair.call("local_irq_enable")
        expected = masked if depth else flags | 0x200
        require(pair.factory.read(LOCK_DEPTH, "I") == (depth,)
                and pair.factory.cpu.get_reg("icfg") == expected, "IRQ unlock")
    return pair.results()


def test_scheduler(elf, app):
    pair = KernelPair(elf, app, (*SCHEDULER_WINDOWS, (LIST, 20)))
    for priorities in ((0,), (0, 1), (0, 1, 1), (0, 7, 7, 7), tuple(range(8))):
        for machine in pair.both:
            seed_scheduler(machine, priorities)
        pair.call("xTaskGetCurrentTaskHandle", result=True)
        for _ in range(2 * len(priorities)):
            pair.call("xTaskSwitchContext", result=True)
        for name in (b"thread0", b"thread1", b"thread2", b"thread7", b"", b"thread"):
            for machine in pair.both:
                machine.write(TIMER, "12s", name)
            pair.call("xTaskGetHandle", TIMER, result=True)
        for _ in range(2):
            pair.call("vTaskSuspendAll")
            pair.call("xTaskSwitchContext", result=True)
            pair.call("xTaskIncrementTick", result=True)
        for _ in range(2):
            pair.call("xTaskResumeAll", result=True)

    for start, delta, budget, abort in itertools.product(
            (0, 0xFFFFFFFD, MAX), (0, 1, 3, 10, 1 << 32), (1, 3, 10, MAX), (0, 1)):
        for machine in pair.both:
            tasks = seed_scheduler(machine, now=start)
            machine.write(tasks[-1] + ABORTED, "B", abort)
            machine.write(TIMER + 8, "I", budget)
        pair.call("vTaskSetTimeOutState", TIMER)
        for machine in pair.both:
            machine.write(TICKS, "I", (start + delta) & MAX)
            machine.write(WRAPS, "I", (start + delta) >> 32)
        pair.call("xTaskCheckForTimeOut", TIMER, TIMER + 8, result=True)

    # Exercise the two delay lists and the special event-only infinite wait
    # while another ready task may still own the same priority bit.
    for start, duration, forever, priorities in itertools.product(
            (0, 1, MAX - 1, MAX), (0, 1, 2, MAX), (0, 1), ((0, 3), (0, 3, 3))):
        for machine in pair.both:
            running = seed_scheduler(machine, priorities, now=start)[-1]
            machine.write(running + ABORTED, "B", 1)
        pair.call("vTaskSuspendAll")
        pair.call("prvAddCurrentTaskToDelayedList", duration, forever)
        require(pair.factory.read(running + ABORTED, "B") == (0,), "Delay abort flag reset")

    for start, duration, action in itertools.product(
            (0, MAX - 1, MAX), (1, 2, 3, MAX), ("sleep", "timeout", "wake", "defer")):
        for machine in pair.both:
            seed_scheduler(machine, now=start)
            empty(machine, LIST)
        if action == "sleep":
            pair.call("os_time_dly", duration)
        else:
            pair.call("vTaskSuspendAll")
            pair.call("vTaskPlaceOnEventList", LIST, duration)
            pair.call("xTaskResumeAll", result=True)
            pair.call("os_time_dly", 0)
        for machine in pair.both:
            switch(machine)
        if action == "defer":
            pair.call("vTaskSuspendAll")
        if action in ("wake", "defer"):
            pair.call("xTaskRemoveFromEventList", LIST, result=True)
        if action == "defer":
            pair.call("xTaskResumeAll", result=True)
        for _ in range(5):
            pair.call("xTaskIncrementTick", result=True)
    return pair.results()


def test_send(elf, app):
    pair = KernelPair(elf, app, ((QUEUE, 80), (STORAGE, 256)))
    for device in pair.both:
        seed_scheduler(device)
        device.store(STORAGE + 96, b"from task   ")
        device.store(STORAGE + 192, b"from IRQ    ")
    pair.call("xQueueGenericCreateStatic", 2, 12, STORAGE, QUEUE, 0, result=True)
    pair.call("xQueueGenericSend", QUEUE, STORAGE + 96, 0, 0, result=True)
    pair.call("xQueueGenericSendFromISR", QUEUE, STORAGE + 192, 0, 0)
    for device in pair.both:
        require(device.load(STORAGE, 24) == b"from task   from IRQ    ", "Posted messages")
    return pair.results()


def test_queues(elf, app):
    pair = KernelPair(elf, app, (*SCHEDULER_WINDOWS, (QUEUE - 8, 768)))
    rng = random.Random(0x1AAE)
    source, target, preempt = STORAGE + 256, STORAGE + 288, STORAGE + 320
    for capacity, width in itertools.product((1, 2, 7), (1, 4, 12, 23)):
        initial = rng.randbytes(768)
        for machine in pair.both:
            seed_scheduler(machine)
            machine.cpu.poke(QUEUE - 8, initial)
        pair.call("xQueueGenericCreateStatic", capacity, width, STORAGE, QUEUE, 0, result=True)
        expected = []
        for i in range(50):
            action = rng.randrange(5)
            data = rng.randbytes(width)
            for machine in pair.both:
                machine.cpu.poke(source, data)
            if action < 2:
                if action == 0:
                    result = pair.call("xQueueGenericSend", QUEUE, source, 0, 0, result=True)
                    require(result == (len(expected) < capacity), "Queue full")
                else:
                    pair.call("xQueueGenericSendFromISR", QUEUE, source, preempt, 0)
                if len(expected) < capacity:
                    expected.append(data)
            else:
                if action == 2:
                    pair.call("xQueueReceiveFromISR", QUEUE, target, 0)
                else:
                    result = pair.call("xQueueGenericReceive", QUEUE, target, 0,
                                       int(action == 4), result=True)
                    require(result == bool(expected), "Queue empty")
                if expected:
                    require(pair.factory.cpu.peek(target, width) == expected[0], "FIFO order")
                    if action != 4:
                        expected.pop(0)
            pair.call("prvIsQueueEmpty", QUEUE, result=True)
            count = pair.call("uxQueueMessagesWaiting", QUEUE, result=True)
            require(count == len(expected), "Queue length")

    for flags, tokens, ticks in itertools.product((0x300, 0x100, 0x201, 0x280),
                                                   (0, 1, 2, 254, 255), (0, 1, MAX)):
        for machine in pair.both:
            task = seed_scheduler(machine)[-1]
            if not tokens:
                machine.write(task + ABORTED, "B", 1)
        pair.call("os_sem_create", QUEUE, tokens)
        for machine in pair.both:
            machine.cpu.set_reg("icfg", flags)
        status = pair.call("os_sem_pend", QUEUE, ticks, result=True)
        require(status == (3 if flags & 255 else 0 if tokens else 11), "Wait status")
        pair.call("os_sem_post", QUEUE)

    # A locked semaphore defers wakeups in the queue write lock. Once
    # full, further IRQ posts leave both counters alone.
    for tokens, lock in itertools.product((0, 253, 254, 255), (0, 1, 126)):
        for machine in pair.both:
            seed_scheduler(machine)
        pair.call("os_sem_create", QUEUE, tokens)
        for machine in pair.both:
            machine.write(QUEUE + field("Queue.write_lock"), "B", lock)
            machine.cpu.set_reg("icfg", 0x201)
        for sent in (1, 2, 3):
            pair.call("os_sem_post", QUEUE)
            accepted = min(sent, 255 - tokens)
            require(pair.factory.read(QUEUE + COUNT, "I") == (tokens + accepted,),
                    "Locked semaphore count")
            require(pair.factory.read(QUEUE + field("Queue.write_lock"), "B") == (lock + accepted,),
                    "Deferred semaphore wake count")

    # An unlocked queue can wake a blocked sender or receiver even while
    # the scheduler is suspended. A task that removes an item can also
    # wake a producer waiting on the queue's senders list. Only the send
    # IRQ takes a preemption flag.
    for suspended, duration, operation in itertools.product(
            (False, True), (3, MAX), ("receive", "task_receive", "send", "send_notify")):
        receiving = operation in ("receive", "task_receive")
        notify = operation == "send_notify"
        for machine in pair.both:
            idle, waiting = seed_scheduler(machine)
            machine.write(preempt, "I", 0)
            # A preceding IRQ receive may have left the same word here.
            machine.write(source, "I", 0xC0FFEE)
            machine.write(target, "I", 0xDEADBEEF)
        pair.call("xQueueGenericCreateStatic", 1, 4, STORAGE, QUEUE, 0, result=True)
        if receiving:
            pair.call("xQueueGenericSend", QUEUE, source, 0, 0, result=True)
        pair.call("vTaskSuspendAll")
        pair.call("vTaskPlaceOnEventList", QUEUE + (SENDERS if receiving else RECEIVERS), duration)
        pair.call("xTaskResumeAll", result=True)
        pair.call("os_time_dly", 0)
        for machine in pair.both:
            switch(machine)
        require(pair.factory.read(RUNNING, "I") == (idle,), "Task did not block")
        if suspended:
            pair.call("vTaskSuspendAll")
        if operation == "task_receive":
            require(pair.call("xQueueGenericReceive", QUEUE, target, 0, 0, result=True) == 1,
                    "Task received the only queued item")
        elif receiving:
            pair.call("xQueueReceiveFromISR", QUEUE, target, 0)
        else:
            pair.call("xQueueGenericSendFromISR", QUEUE, source, preempt if notify else 0, 0)
        if receiving:
            require(pair.factory.read(target, "I") == (0xC0FFEE,), "Copied the queued item")
        require(list(members(pair.factory, PENDING_READY)) == ([waiting] if suspended else []),
                "Deferred queue wakeup")
        require(pair.factory.read(preempt, "I") == (int(notify),), "Preemption request")
        if suspended:
            pair.call("xTaskResumeAll", result=True)
        elif operation != "task_receive":
            pair.call("os_time_dly", 0)
        for machine in pair.both:
            switch(machine)
        require(pair.factory.read(RUNNING, "I") == (waiting,), "Woken task")

    # A locked queue accumulates transfers, one wakeup apiece. The two
    # lock bytes use opposite event lists. An extra transfer has no waiter.
    for receiving, transfers in itertools.product((False, True), (1, 2, 3)):
        for machine in pair.both:
            idle, low, high = seed_scheduler(machine, (0, 3, 6))
        pair.call("xQueueGenericCreateStatic", 3, 4, STORAGE, QUEUE, 0, result=True)
        if not receiving:
            for _ in range(3):
                pair.call("xQueueGenericSend", QUEUE, source, 0, 0, result=True)
        waiters = QUEUE + (RECEIVERS if receiving else SENDERS)
        for task in (high, low):
            require(pair.factory.read(RUNNING, "I") == (task,), "Blocking task")
            pair.call("vTaskSuspendAll")
            pair.call("vTaskPlaceOnEventList", waiters, MAX)
            pair.call("xTaskResumeAll", result=True)
            pair.call("os_time_dly", 0)
            for machine in pair.both:
                switch(machine)
        pair.call("vTaskSuspendAll")
        for machine in pair.both:
            machine.write(QUEUE + READ_LOCK, "bb", 0, 0)
        for _ in range(transfers):
            if receiving:
                pair.call("xQueueGenericSendFromISR", QUEUE, source, 0, 0)
            else:
                pair.call("xQueueReceiveFromISR", QUEUE, target, 0)
        require(list(members(pair.factory, waiters)) == [high, low], "Locked waiters")
        pair.call("prvUnlockQueue", QUEUE)
        require(pair.factory.read(QUEUE + READ_LOCK, "bb") == (-1, -1), "Released queue locks")
        require(list(members(pair.factory, PENDING_READY)) == [high, low][:transfers],
                "Pending wake order")
        require(pair.factory.read(RUNNING, "I") == (idle,), "Preemption before resume")
        pair.call("xTaskResumeAll", result=True)
        for machine in pair.both:
            switch(machine)
        require(pair.factory.read(RUNNING, "I") == (high,), "First woken task")

    for lock in (-1, 0, 1, 126, 127):
        for machine in pair.both:
            seed_scheduler(machine)
        pair.call("xQueueGenericCreateStatic", 4, 4, STORAGE, QUEUE, 0, result=True)
        for machine in pair.both:
            machine.write(QUEUE + READ_LOCK, "bb", lock, lock)
        pair.call("xQueueGenericSendFromISR", QUEUE, source, 0, 0)
        pair.call("xQueueReceiveFromISR", QUEUE, target, 0)
        pair.call("prvUnlockQueue", QUEUE)
    return pair.results()


def test_mutex(elf, app):
    pair = KernelPair(elf, app, (*SCHEDULER_WINDOWS, (QUEUE - 8, 96)))
    for flags, depth in itertools.product((0, 0x100, 0x200, 0x300, 0x301, 0x380), (1, 2, 4)):
        for machine in pair.both:
            idle, owner, other = seed_scheduler(machine, (0, 1, 5))
            machine.write(RUNNING, "I", owner)
        pair.call("os_mutex_create", QUEUE)
        for _ in range(depth):
            pair.call("os_mutex_pend", QUEUE, 0, result=True)
        for machine in pair.both:
            machine.cpu.set_reg("icfg", flags)
        pair.call("interrupt_masked", result=True)
        pair.call("os_mutex_pend", QUEUE, 1, result=True)
        pair.call("os_mutex_post", QUEUE)
        for machine in pair.both:
            machine.cpu.set_reg("icfg", 0x300)
            machine.write(RUNNING, "I", other)
            machine.write(other + ABORTED, "B", 1)
        pair.call("os_mutex_post", QUEUE)
        pair.call("os_mutex_pend", QUEUE, 7, result=True)
        for machine in pair.both:
            machine.write(RUNNING, "I", owner)
        for _ in range(depth):
            pair.call("os_mutex_post", QUEUE)
        require(pair.factory.read(owner + field("Task.mutexes"), "I") == (0,), "Held mutexes")
        require(pair.factory.read(QUEUE + COUNT, "I") == (1,), "Mutex was not released")
    return pair.results()
