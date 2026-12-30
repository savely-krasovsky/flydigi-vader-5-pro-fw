"""System events from interrupt producers to the consumer's shared record."""

from binascii import crc_hqx
from collections import deque
from struct import pack

from addresses import at, field, size
from context import JIFFIES, TASK_ENTRY
from events import CURRENT, DISPATCHER, EVENT_SIZE, HEADER, READ, RING_SIZE
from idle import Startup
from kernel import READY as READY_LISTS
from kernel import RUNNING, SCHEDULER, TICKS
from machine import RETURN, require
from memory import POOL_WINDOWS
from p33 import WRITE
from pointers import LinkedAddress, PointerBindings
from storage import CRC, CRC_LOCK, Storage
from test_diff_le import list_entries
from test_diff_memory import MemoryPair
from test_diff_tasks import NAME, TASK_WINDOWS, boot

READY = NAME+56
EVENT = NAME+144
CALLBACK = 0x1DF1000
QUEUE_SIZE = HEADER + RING_SIZE


def setup(elf, app):
    pair = boot(elf, app)
    pair.windows += ((DISPATCHER, size("events")), (CURRENT, size("SystemEvent")))
    return pair


def post(pair, data):
    for cpu in pair.both:
        cpu.store(EVENT, data)
    pair.call("event_post", EVENT, budget=30000)


def read(pair, queue, expected):
    length = pair.call("cbuf_read", queue, CURRENT, EVENT_SIZE, result=True)
    require(length == len(expected), "Event size")
    require(pair.factory.load(CURRENT, 20) == expected.ljust(20, b"\0"), "Delivered event")


def test_event(elf, app):
    pair = setup(elf, app)
    # The registry appends free and active records with the same list
    # operation. Existing callback data and CRC bytes survive the relink.
    head = at("events", "handlers")
    for cpu in pair.both:
        cpu.write(head, "2I", head, head)
    previous = head
    for node in (NAME, NAME + size("Listener")):
        for cpu in pair.both:
            cpu.store(node, bytes(range(size("Listener"))))
        pair.call("append_listener", node)
        require(pair.factory.read(node, "2I") == (head, previous), "Listener links")
        require(pair.factory.read(previous, "I") == (node,), "Previous tail")
        require(pair.factory.read(head + 4, "I") == (node,), "New tail")
        require(pair.factory.load(node + field("Listener.context"), 20) == bytes(range(8, 28)),
                "Listener payload")
        previous = node
    pair.call("cbuf_read", 0, CURRENT, EVENT_SIZE, result=True)
    pair.call("cbuf_write", 0, EVENT, EVENT_SIZE, result=True)
    pair.call("os_sem_create", READY, 0)
    for cpu in pair.both:
        cpu.write(at("events", "ready"), "I", READY)
    expected = deque()
    calls = 0
    for i in range(100):
        message = pack("<B3xIIII", 4, 0x43484700, i, 2*i, i+100)
        post(pair, message)
        if not i:
            queue, = pair.factory.read(at("events", "queue"), "I")
            require(queue, "First event allocates ring")
            pair.windows += ((queue, QUEUE_SIZE),)
            pair.check("New queue")
        calls += 1
        if len(expected) < 12:
            expected.append(message)
        require(pair.factory.read(READY + field("Queue.count"), "I") == (calls,),
                "Wake even on overflow")
        if i % 4 == 3 and i >= 15:
            for _ in range(3):
                read(pair, queue, expected.popleft())
    while expected:
        read(pair, queue, expected.popleft())
    read(pair, queue, b"")

    # A complete record can end exactly at the buffer limit. The producer
    # and consumer keep that one-past pointer until the next operation.
    begin = queue + HEADER
    for offset in range(0, 257, 4):
        event = pack("<5I", 4, 0x43484700, offset, offset + 1, offset + 2)
        for cpu in pair.both:
            cpu.write(queue + READ, "3I", *([begin + offset] * 3))
            cpu.store(EVENT, event)
        count = pair.call("cbuf_write", queue, EVENT, EVENT_SIZE, result=True)
        require(count == len(event), "Complete event write")
        read(pair, queue, event)
        end = begin + offset + count
        if end > begin + 256:
            end -= 256
        require(pair.factory.read(queue + READ, "5I") == (end, end, end, 0, 0),
                "Read, write and pending cursors after draining a single event")
    counts, visited = pair.results()
    extra, coverage = compare_exhaustion(elf, app)
    counts.update(extra)
    return counts, visited | coverage


def compare_exhaustion(elf, app):
    # Fail only at the malloc boundary. The registry sets initialized
    # before allocating its two listeners, so a retry allocates just one.
    pair = setup(elf, app)
    head = at("events", "handlers")
    for cpu in pair.both:
        def deny(size, *_, cpu=cpu):
            cpu.events.append(size)
            return 0

        cpu.hook(cpu.symbols["malloc"], deny)
    status = pair.call("event_queue_create", result=True)
    require(status == 0xfffffff4 and all(cpu.events == [QUEUE_SIZE] for cpu in pair.both),
            "Event queue allocation status")
    status = pair.call("event_start", result=True)
    require(status == 0xfffffff4 and all(cpu.events == [2*size("Listener")] for cpu in pair.both),
            "Listener pool allocation status")
    pair.call("register_sys_event_handler", 255, 1, 0, CALLBACK)
    require(pair.rebuilt.cpu.r[0] == 0xFFF4, "Listener allocation status as u16")
    for cpu in pair.both:
        require(cpu.events == [size("Listener")], "Single listener allocation")
        require(cpu.read(DISPATCHER, "B4xB") == (1, 255) and
                cpu.read(at("events", "owner"), "6I") == (0, 0, 0, 0, cpu.at(head), cpu.at(head)),
                "Failed registration retains an initialized, empty list")
    return pair.results()


def test_keys(elf, app):
    pair = setup(elf, app)
    pair.call("event_queue_create", result=True, budget=30000)
    queue, = pair.factory.read(at("events", "queue"), "I")
    pair.windows += ((queue, QUEUE_SIZE),)
    pair.call("os_sem_create", READY, 0)
    wakes = 0
    for enabled, active in ((1, 0), (0, 1), (1, 1), (0x80, 0x80), (0, 0)):
        for cpu in pair.both:
            cpu.write(at("events", "filter_keys"), "BBB", enabled, active, 255)
            cpu.write(at("events", "ready"), "I", READY)
        for action, key, skip in ((1, 3, True), (2, 3, True), (2, 5, False),
                                  (0, 3, False), (1, 7, True), (3, 7, False)):
            msg = pack("<B7xBBB9x", 1, 0, action, key)
            post(pair, msg)
            suppressed = skip and (enabled or active)
            if not suppressed:
                wakes += 1
            require(pair.factory.read(READY + field("Queue.count"), "I") == (wakes,),
                    "Only queued keys wake the task")
            read(pair, queue, b"" if suppressed else msg)
    return pair.results()


class Registry(Storage):
    """Record what goes into the checksum of each listener."""

    def __init__(self, **options):
        self.crc_input = bytearray()
        super().__init__(seed=False, **options)
        self.start_stacks()

    def mmio(self, address, width, write, value):
        if write and address == CRC:
            self.crc_input.append(value)
        return super().mmio(address, width, write, value)


class EventPort(Registry):
    listener_context = 0
    # The producer and the callback share the dispatch record.
    windows = ((DISPATCHER, size("events")), (CURRENT, size("SystemEvent")), (NAME, 256))

    def __init__(self, **options):
        super().__init__(**options)
        self.delivery = []
        self.skipped = None
        for i in range(3):
            self.hook(CALLBACK+2*i, lambda event, arg, *_, slot=i: self.handle(event, arg, slot))

    def handle(self, event, argument, slot):
        require((event, argument) == (self.at(CURRENT), self.listener_context), "Event callback ABI")
        kind, = self.read(event, "B")
        require(self.read(at("events", "key_busy"), "B") == (int(kind == 1),), "Key dispatch guard")
        self.delivery.append((kind, slot))
        data, = self.read(event + field("SystemEvent.payload"), "I")
        if kind == 4 and data == 10:
            # The dispatcher acquires a missing owner after a callback,
            # then keeps it through the rest of that event.
            if slot == 1:
                # The saved name has its own storage, separate from the task.
                self.write(at("events", "owner"), "I", NAME+12)
            if slot == 0:
                self.write(at("events", "owner"), "I", NAME+24)
        if kind == 16 and data == 12:
            # Broadcast affects the current event and clears consumption
            # between listeners, even after the type becomes restricted.
            if slot == 1:
                self.write(at("events", "selected_types"), "BB", 16, 1)
                self.write(event + field("SystemEvent.consumed"), "B", 1)
            else:
                require(self.read(event + field("SystemEvent.consumed"), "B") == (0,),
                        "Consumed broadcast")
        require((kind, data) not in ((4, 11), (16, 13)), "Owner-only event reached another task")
        # During a device event, take the next listener out of the chain
        # and put it back from the final callback. Both calls happen before
        # the dispatcher regains the interrupt lock.
        if kind == 4 and data == 9:
            if slot == 1:
                first, = self.read(at("events", "handlers"), "I")
                middle, = self.read(first, "I")
                last, = self.read(middle, "I")
                self.skipped = first, middle, last
                self.write(first, "I", last)
                self.write(last+4, "I", first)
            elif slot == 2:
                first, middle, last = self.skipped
                self.write(first, "I", middle)
                self.write(last+4, "I", middle)
                self.skipped = None
        if kind == 1 and slot == 0:
            self.write(event + field("SystemEvent.consumed"), "B", 1)

    def run_listener(self, task):
        # Stop the dispatcher at its wait. Give the owner its own stack,
        # dispatch the real mailbox callback and leave a marker to end task_wait.
        cpu = self.cpu
        saved = cpu.r[:]
        special = {name: cpu.get_reg(name) for name in ("sp", "rets", "psr")}
        pc = cpu.pc
        stack = self.call_stack
        self.call_stack = 0x18D00
        current, = self.read(RUNNING, "I")
        self.write(RUNNING, "I", task)
        self.call(self.symbols["os_taskq_post_type"], NAME, 0x400001, 0, 0)
        self.call(self.symbols["task_wait"], NAME+40, budget=30000)
        require(self.read(NAME+40, "I") == (0x400001,), "Mailbox marker")
        self.write(RUNNING, "I", current)
        self.call_stack = stack
        for index, value in enumerate(saved):
            cpu.set_reg(index, value)
        for name, value in special.items():
            cpu.set_reg(name, value)
        cpu.pc = pc

    def dispatch(self, task, callbacks=(CALLBACK, CALLBACK+2, CALLBACK+4)):
        wait = self.symbols["os_sem_pend"]
        stops = wait, wait+0x2000000
        for pc in stops:
            self.cpu.add_breakpoint(pc)
        self.cpu.set_reg("sp", self.call_stack)
        self.cpu.set_reg("rets", RETURN)
        self.cpu.pc = self.symbols["event_task"]
        for _ in range(17):
            self.resume(self.cpu.pc, 60000, stops)
            semaphore, ticks = self.cpu.r[:2]
            if not ticks:
                require(self.read(at("events", "ready"), "I") == (semaphore,),
                        "Waiting for new events")
                return
            require(ticks == 4000, "Callback timeout")
            # The words of the call are somewhere in the frame of the dispatcher.
            frame = self.read(self.cpu.get_reg("sp"), "10I")
            start = frame.index(0x202) - 1
            callback, *args = frame[start:start+5]
            require(callback in callbacks, "Registered event handler")
            require(args == [0x202, self.at(CURRENT), self.listener_context, semaphore],
                    "Five callback words")
            self.run_listener(task)
            require(self.read(semaphore + field("Queue.count"), "I") == (1,),
                    "Mailbox posted completion")
        raise AssertionError("Event task did not drain the ring")


class RegistryPair(MemoryPair):
    def __init__(self, elf, app, windows, model=EventPort):
        super().__init__(elf, app, windows, model)
        self.idents = []

    def check(self, name):
        self.check_registration()
        super().check(name)

    def check_registration(self):
        """Check the checksum of a new listener. It covers the address of the
        task name, so each image has an identifier of its own."""
        inputs = [bytes(cpu.crc_input) for cpu in self.both]
        if len(inputs[0]) != size("Listener"):
            return
        idents = LinkedAddress(*(crc_hqx(data, 0) for data in inputs))
        for cpu, ident in zip(self.both, idents, strict=True):
            require(cpu.regs[CRC + 4] == ident, "Checksum of the whole listener")
            cpu.crc_input.clear()
            cpu.regs[CRC + 4] = 0
            cpu.writes[:] = [(address, 0 if address == CRC else value)
                             for address, value in cpu.writes]
        listeners = [node for node in list_entries(self.factory, at("events", "handlers"))
                     if self.factory.read(node + field("Listener.id"), "H") == idents[:1]]
        require(len(listeners) == 1, "One new listener")
        self.idents.append(idents)
        # A listener can lie across two pages that are apart in memory.
        for name, *targets in (("callback", "app_core_event_handler", "usb_device_dispatch"),
                               ("task", "core_name"), ("id", idents)):
            address = self.factory.physical(listeners[0] + field(f"Listener.{name}"))
            for target in targets:
                self.bind_pointer(address, target)
        callback = field("Listener.callback")
        self.registration, linked = (data[:callback] + data[callback + 8:] for data in inputs)
        # Either of the two retained links can point back to the list head.
        links = PointerBindings()
        head = self.address(at("events", "handlers"))
        for offset in (0, 4):
            links.bind(offset, *head)
        require(links.expected(0, self.registration) == linked,
                "Listener fields and links in the checksum")

    def bind_mailbox(self, queue):
        """Expect the identifiers of the listeners in posted messages."""
        start, end = self.factory.read(queue, "2I")
        for ident in self.idents:
            header = LinkedAddress(*(0x30000005 | value << 8 for value in ident))
            for address in range(start, end, 4):
                self.bind_pointer(address, header)
                self.bind_pointer(self.factory.physical(address), header)


class EventPair(RegistryPair):
    def check(self, name):
        if name == "event_start":
            # The scheduler selects sys_event before its first dispatch. The
            # initial RTI will fetch the entry point from its saved frame.
            task, = self.factory.read(RUNNING, "I")
            frame, = self.factory.read(task, "I")
            pc = self.bind_pointer(self.factory.physical(frame), "event_task")
            for cpu, entry in zip(self.both, pc, strict=True):
                require(cpu.read(RUNNING, "I") == (task,) and
                        cpu.load(task + field("Task.name"), 10) == b"sys_event\0" and
                        cpu.read(task, "I") == (frame,) and cpu.read(frame, "I") == (entry,),
                        "Initial system event context")
        super().check(name)


def check_subscription(elf):
    """Only the SDK interface exposes a subscription mask and caller context."""
    cpu = EventPort(elf=elf)
    cpu.call("mailbox_init")
    cpu.write(NAME, "12s", b"app_core")
    cpu.call("task_create", TASK_ENTRY, 0, NAME, budget=40000)
    owner = cpu.call("xTaskGetHandle", NAME)
    cpu.call("event_start", budget=30000)
    cpu.write(RUNNING, "I", owner)
    cpu.listener_context = NAME + 12
    cpu.call("register_sys_event_handler", 4, 2, cpu.listener_context, CALLBACK, budget=30000)
    for kind in (16, 4, 1):
        cpu.write(EVENT, "B19x", kind)
        cpu.call("event_post", EVENT, budget=30000)
    dispatcher = cpu.call("xTaskGetHandle", cpu.symbols["event_name"])
    cpu.write(RUNNING, "I", dispatcher)
    cpu.dispatch(owner)
    require(cpu.delivery == [(4, 0)], "Device subscription filters unrelated events")


def test_service(elf, app):
    check_subscription(elf)
    pair = EventPair(elf, app, (*TASK_WINDOWS, *EventPort.windows,
                               (CRC_LOCK, size("Queue"))))
    pair.call("mailbox_init")
    for cpu in pair.both:
        cpu.write(NAME, "12s", b"app_core")
        cpu.write(NAME+12, "12s", b"app_core")
        cpu.write(NAME+24, "8s", b"btstack")
    pair.call("task_create", 0x1DF0000, 0, NAME, budget=40000)
    owner = pair.call("xTaskGetHandle", NAME, result=True)
    queue = pair.call("mailbox_find", owner, result=True)
    post(pair, pack("<B3xIIII", 4, 0x43484700, 3, 4, 0))
    pair.call("event_start", result=True, budget=30000)
    pair.call("event_start", result=True)
    for cpu in pair.both:
        cpu.write(RUNNING, "I", owner)
    # The pool is one allocation holding two consecutive listeners. Removing
    # a free entry updates its neighbours but preserves the links in its CRC.
    first, second = pair.factory.read(at("events", "handlers"), "II")
    require(second == first + size("Listener"), "Two pooled listeners")
    for index, priority in enumerate((2, 7, 2)):
        if index < 2:
            links = pair.factory.load((first, second)[index], 8)
        tick = (0x12340000, 0xFFFF, 0x10001)[index]
        for cpu in pair.both:
            cpu.write(JIFFIES, "I", tick)
        pair.call("register_sys_event_handler", 255, priority, 0, CALLBACK+2*index, budget=30000)
        require(pair.rebuilt.cpu.r[0] == pair.idents[-1].linked, "Returned listener ID")
        record = pair.registration
        if index < 2:
            require(record[:8] == links, "Pooled listener retains its previous links")
        require(len(record) == 20 and record[12:18] == pack("<4BH", 0, 0, priority, 255,
                                                           tick & 0xFFFF),
                "Listener flags, priority, type mask and tick before registration")
    post(pair, pack("<B7xBBB9x", 1, 0, 0, 7))
    post(pair, pack("<B3xIIII", 16, 0x43545200, 1, 0, 0))
    post(pair, pack("<B3xIIII", 4, 0x43484700, 9, 0, 0))
    for value in (10, 11):
        post(pair, pack("<B3xIIII", 4, 0x43484700, value, 0, 0))
    for value in (12, 13):
        post(pair, pack("<B3xIIII", 16, 0x43545200, value, 0, 0))
    event_name = pair.address("event_name")
    dispatcher = pair.call("xTaskGetHandle", event_name, result=True)
    for cpu in pair.both:
        cpu.write(RUNNING, "I", dispatcher)
        # Device events initially have a selected type but no owner.
        cpu.write(at("events", "selected_types"), "B", 4)
        cpu.dispatch(owner)
        require(cpu.delivery == [(4, 1), (4, 0), (4, 2), (1, 1), (1, 0),
                                 (16, 1), (16, 0), (16, 2), (4, 1), (4, 2),
                                 (4, 1), (4, 0), (4, 2), (16, 1), (16, 0), (16, 2)],
                "Priority, registration order, consumption and live successor")
        require(cpu.skipped is None, "Event listener restored")
        require(cpu.read(at("events", "selected_types"), "BB") == (16, 0),
                "Broadcast persisted after delivery")
        require(cpu.read(at("events", "owner"), "I") == (NAME+24,), "Owner update lost")
    pair.bind_mailbox(queue)
    pair.check("System event dispatch")
    counts, visited = pair.results()
    extra, coverage = compare_timeout(elf, app)
    counts.update(extra)
    return counts, visited | coverage


def compare_timeout(elf, app):
    """A full mailbox delays posting. An unanswered post times out on tick 4000."""

    class Reset(Exception):
        pass

    class ScheduledEvents(Registry, Startup):
        def p33_access(self, op, address, value):
            if op == WRITE and address == 0xA0 and value & 16:
                raise Reset

    pair = RegistryPair(elf, app, ((SCHEDULER, 52), (READY_LISTS, 268),
                                 (CURRENT, size("SystemEvent")), (DISPATCHER, size("events")),
                                 (CRC_LOCK, size("Queue"))), ScheduledEvents)
    pair.call("mailbox_init")
    for cpu in pair.both:
        cpu.write(NAME, "12s", b"app_core")
        cpu.write(EVENT, "B3xIIII", 4, 0x43484700, 5, 0, 0)
    pair.call("task_create", TASK_ENTRY, 0, NAME)
    owner = pair.call("xTaskGetHandle", NAME, result=True)
    queue = pair.call("mailbox_find", owner, result=True)
    # A task that gives up the processor keeps the stack pages below its frames.
    # Their number, and so the pages the others get, depends on the compiler.
    pair.windows = tuple(window for window in pair.windows if window not in POOL_WINDOWS)
    pair.windows += ((queue, size("Queue") + 128),)
    for cpu in pair.both:
        cpu.track_task(TASK_ENTRY, owner)
        require(cpu.start(scheduler=True) == owner, "Initial event owner")
        args = (2, CALLBACK) if cpu.factory else (255, 2, 0, CALLBACK)
        require(cpu.invoke("register_sys_event_handler", *args) == owner,
                "First registration launches sys_event")
    pair.check("Register before event startup")

    for cpu in pair.both:
        for _ in range(32):
            require(cpu.invoke("os_taskq_post_type", NAME, 0x400001, 0, 0) == owner and
                    cpu.cpu.r[0] == 0, "Fill event owner's mailbox")
        require(cpu.invoke("event_post", EVENT) == owner and
                cpu.read(queue + field("Queue.count"), "I") == (32,), "Full mailbox before retry")
    pair.check("Dispatch into full mailbox")
    for cpu in pair.both:
        require(cpu.invoke("task_flush") == owner, "Drain event owner's mailbox")
        require(cpu.tick() == owner and cpu.read(queue + field("Queue.count"), "I") == (0,),
                "Early retry")
        require(cpu.tick() == owner and cpu.read(queue + field("Queue.count"), "I") == (6,),
                "Two-tick retry")
        header, callback, flags, event, context, sem = cpu.read(queue + size("Queue"), "6I")
        listener, = cpu.read(at("events", "handlers"), "I")
        ident, = cpu.read(listener + field("Listener.id"), "H")
        require(header == (0x30000005 | ident << 8) and
                (callback, flags, event, context) == (CALLBACK, 0x202, cpu.at(CURRENT), 0),
                "Pending event callback")
        require(cpu.read(sem + field("Queue.receivers.count"), "I") == (1,),
                "Dispatcher awaiting completion")
    pair.bind_mailbox(queue)
    pair.check("Dispatch after mailbox retry")

    # Leave this callback in the owner's queue. The system task's real
    # semaphore wait must expire exactly 40 seconds after posting.
    for cpu in pair.both:
        for _ in range(3999):
            require(cpu.tick() == owner, "Premature event timeout")
        try:
            cpu.tick()
        except Reset:
            require(cpu.read(TICKS, "I") == (4002,), "Event timeout tick")
        else:
            raise AssertionError("Expected event timeout reset")
    require(at("event_abort") in pair.factory.visited, "Expected event_abort")
    require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "Event timeout P33 sequence")
    pair.check("Event timeout reset")
    return pair.results()
