"""Follow application selection, message dispatch and charger events."""

from collections import Counter
from struct import pack

from board import CONTROLLER
from diff_adc import Conversions
from diff_event import EVENT, EventPair, EventPort
from diff_kernel import KernelPair
from diff_reset import load_image
from diff_tasks import NAME
from diff_user_config import RANDOM, check
from events import CURRENT, DISPATCHER, voice_event
from kernel import RUNNING
from machine import Machine, require

APPS, ACTIVE, LOCK = 0x4F74, 0x293C, CONTROLLER+2284
DONGLE, IDLE = 0x1E146AA, 0x1E1639C
INTENT, SEM, RESULT = 0x18080, 0x180A0, 0x18100
CHARGE = CONTROLLER+336
WINDOWS = ((APPS, 64), (ACTIVE, 8), (LOCK, 80), (CHARGE, 4))


class AppBoot(Conversions):
    def start(self):
        self.regs[RANDOM] = 0x12345678
        self.samples = iter([584]*10 + [375]*10)
        self.boot()
        target = self.symbols.get("dongle_transition", 0x1E034D2)
        self.cpu.add_breakpoint(target)
        self.resume(self.cpu.pc, 1800000, (target,))
        dongle = self.symbols["dongle_app"] if "__relocate_cfg" in self.symbols else APPS
        require(self.cpu.pc == target and self.cpu.r[:3] == [dongle, 0, 0], "Create dongle")


def bind_applications(pair):
    # The registry contains pointers to flash. Check the names and both
    # function slots as well as the pointers to the two operations tables.
    def bind(entry, text, name, ops, transition, event):
        label = pair.bind_pointer(entry+12, *name)
        table = pair.bind_pointer(entry+28, *ops)
        handlers = zip(pair.address(*transition), pair.address(*event), strict=True)
        for cpu, address, vtable, callbacks in zip(pair.both, label, table, handlers, strict=True):
            require(cpu.load(address, len(text)) == text, "Application name")
            require(cpu.read(vtable, "2I") == callbacks, "Application operations")
        return label

    dongle = bind(APPS, b"dongle\0", (DONGLE, "dongle_name"), (0x1E143DC, "dongle_ops"),
                  (0x1E034D2, "dongle_transition"), (0x1E03A96, "dongle_event"))
    idle = bind(APPS+32, b"idle\0", (IDLE, "idle_app_name"), (0x1E143E4, "idle_app_ops"),
                (0x1E03B34, "idle_transition"), (0x1E03B4A, "idle_event"))
    return dongle, idle


def compare_boot(elf, app):
    pair = KernelPair(elf, app, (*WINDOWS, (DISPATCHER, 36)), AppBoot)
    bind_applications(pair)
    a, b = pair.both
    load_image(b, elf)
    for cpu in (a, b):
        cpu.start()
    check(a, b)
    pair.check("Application boot")
    require(a.io == b.io and a.regs == b.regs and a.cycles == b.cycles, "Application I/O")
    return Counter(app_core=1), a.coverage()


class AppPort(EventPort):
    def __init__(self, **options):
        super().__init__(**options)
        self.fail = None
        self.redirect = False
        self.hook(self.symbols.get("dongle_transition", 0x1E034D2), self.transition)

    watch_charge = False

    def run(self, count):
        if not self.watch_charge:
            return super().run(count)
        steps = super().run(1)
        if self.cpu.pc == self.symbols.get("event_post", 0x1E2A1F8):
            self.status_at_post, = self.read(CHARGE, "I")
            self.watch_charge = False
        return steps

    def transition(self, app, state, intent, _):
        require(app == APPS, "Application handle")
        action = self.read(intent+4, "I")[0] if intent else None
        if self.redirect:
            self.write(EVENT+16, "I", RESULT+4)
        self.events.append((state, action))
        return 17 if self.fail == state else 0


class AppPair(EventPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, (*WINDOWS, (DISPATCHER, 36), (CURRENT, 20)), AppPort)
        self.dongle, self.idle = bind_applications(self)
        self.bind_returns(20, "semaphore_create", 0x2424, 0x16)
        self.bind_returns(12, "application_message", 0x1E2B41A, 0x10, 0x1A)
        # A local SystemEvent is copied into the queue and read into CURRENT.
        self.otg = self.bind_pointer(CURRENT+12, 0x1E16398, "otg_port")
        self.bind_pointer(self.factory.call_stack-20, 0x1E16398, "otg_port")
        self.call("mailbox_init", 0x279C)
        for cpu in self.both:
            cpu.write(NAME, "12s", b"app_core")
        self.call("task_launch", 0x1E29986, 0x1DF0000, NAME, budget=40000)
        owner = self.call("task_find", 0x14EA, NAME, result=True)
        self.call("event_start", 0x1E2A0E8, result=True, budget=30000)
        for cpu in self.both:
            cpu.write(RUNNING, "I", owner)
        self.call("application_start", 0x1E2B32E, budget=50000)
        require(self.factory.events == [(0, None), (1, 1)], "Initial dongle transition")
        self.owner = owner
        self.queue, = self.factory.read(DISPATCHER+16, "I")

    def check(self, name):
        super().check(name)
        require(self.factory.events == self.rebuilt.events, f"{name}: application callbacks")

    def switch(self, name, action, expected=0, fail=None):
        for cpu, address in zip(self.both, name or (0, 0), strict=True):
            cpu.write(INTENT, "4I", address, action, 0, 0)
            cpu.fail = fail
        result = self.call("application_switch", 0x1E2B1B8, INTENT, result=True, budget=30000)
        require(result == (expected & 0xFFFFFFFF), f"Switch result {result:#x}")


def compare(elf, app):
    pair = AppPair(elf, app)
    charger = 0x43484700
    statuses = (1, 2, 4, 3, 5, 6)
    for kind, source, code in [(1, charger, 3), (4, 0, 4), *((4, charger, i) for i in range(256))]:
        handled = kind == 4 and source == charger
        initial = 0x55aa55aa
        data = pack("<B3xI B11x", kind, source, code)
        for cpu in pair.both:
            cpu.store(EVENT, data)
            cpu.write(CHARGE, "I", initial)
            cpu.watch_charge = handled and code in (3, 4)
        pair.call("application_event", 0x1E2B18C, EVENT, 0, budget=30000)
        expected = statuses[code] if code < len(statuses) else 7
        require(pair.factory.read(CHARGE, "I") == ((expected if handled else initial),),
                "Charger status")
        size = pair.call("event_dequeue", 0x1E2A4C4, pair.queue, result=True)
        if handled and code in (3, 4):
            require(size == 20, "OTG event")
            for cpu, port in zip(pair.both, pair.otg, strict=True):
                expected = pack("<B3xIB3xI4x", 4, 0x4F544700, 3 if code == 3 else 2, port)
                require(not cpu.watch_charge and cpu.status_at_post == (3 if code == 3 else initial),
                        "Charger status at OTG notification")
                require(cpu.load(port, 4) == b"s:0\0", "OTG port name")
                require(cpu.load(CURRENT, size) == expected, "Complete OTG event, including padding")
        else:
            require(size == 0, "Unrelated event")
    pair.switch(pair.dongle, 1)
    pair.switch(0, 1, -22)
    pair.switch(pair.idle, 2, 17, fail=2)
    pair.switch(pair.idle, 2)
    pair.call("application_event", 0x1E2B18C, EVENT, 0)
    pair.switch(pair.dongle, 1, 17, fail=3)
    pair.switch(pair.dongle, 1)
    pair.switch(0, 0xA1B2C01)
    pair.switch(0, 0xA1B2C00)
    pair.switch(0, 0xA1B2C00)
    pair.switch(0, 0xA1B2C00, -22)
    pair.switch(pair.dongle, 1, 17, fail=0)
    pair.switch(pair.dongle, 1)
    pair.call("semaphore_create", 0x2424, SEM, 0)
    for cpu in pair.both:
        cpu.write(EVENT, "5I", 0x400001, 32, INTENT, SEM, RESULT)
    pair.call("application_message", 0x1E2B41A, EVENT)
    for cpu in pair.both:
        require(cpu.read(SEM+56, "I") == (1,) and cpu.read(RESULT, "I") == (0,), "Completion")
    # The dispatcher fetches the completion address after the transition.
    for cpu in pair.both:
        cpu.write(RESULT, "II", 5, 7)
        cpu.redirect = True
    pair.call("application_message", 0x1E2B41A, EVENT)
    for cpu in pair.both:
        require(cpu.read(RESULT, "II") == (5, 0), "Completion after transition")
    counts, visited = pair.results()
    for steps in (("post",), ("post", "wait"), ("post", "wait", "cancel"),
                  ("post", "delay", "post", "wait", "cancel", "wait"),
                  ("post", "wait", "cancel", "wait", "wait")):
        a, b = RemoteStart(app=app), RemoteStart(elf=elf)
        for cpu in (a, b):
            cpu.start(steps)
        require(a.events == b.events, "Remote start sequence")
        visited.update(a.coverage())
        counts["remote_start"] += 1
    return counts, visited


class RemoteStart(Machine):
    """Run application_start outside app_core with scripted scheduler replies."""

    SEQUENCE = CONTROLLER+170

    def __init__(self, **options):
        super().__init__(**options)
        services = (
            ("mutex_create", 0x21C2, lambda *_: 0),
            ("event_register", 0x1E2A152, lambda *_: 1),
            ("task_current_name", 0x20E0, lambda *_: self.symbols.get("idle_app_name", IDLE)),
            ("malloc", 0x1E2E53E, lambda size, *_: SEM if size == 80 else 0),
            ("semaphore_create", 0x2424, lambda *_: 0),
            ("task_post", 0x259E, self.post),
            ("task_delay", 0x1908, self.delay),
            ("semaphore_wait", 0x2442, self.wait),
            ("task_cancel", 0x2806, self.cancel),
            ("free", 0x1E2E340, self.release),
        )
        for name, target, callback in services:
            self.hook(self.symbols.get(name, target), callback)

    def start(self, steps):
        self.steps = list(steps)
        self.sequence = 0xFFFE
        self.write(self.SEQUENCE, "H", self.sequence)
        self.call(self.symbols.get("application_start", 0x1E2B32E))
        require(not self.steps, "Incomplete submission")
        require(self.read(self.SEQUENCE, "H") == ((self.sequence+1) & 0xFFFF,), "Final sequence")
        require(("free" in self.events) == (len(steps) > 1), "Semaphore lifetime")

    def step(self, name):
        require(self.steps and self.steps.pop(0) == name, f"Unexpected {name}")
        self.events.append(name)
        return self.steps[0] if self.steps else None

    def check_type(self, target, kind):
        require(self.load(target, 9) == b"app_core\0", "Submission target")
        require(kind == 0x400000 | self.sequence, "Stale application request type")

    def advance(self):
        # Another sender can run while the current one is blocked.
        self.sequence = (self.sequence+1) & 0xFFFF
        self.write(self.SEQUENCE, "H", self.sequence)

    def post(self, target, kind, count, args):
        self.check_type(target, kind)
        code, intent, done, result = self.read(args, "4I")
        require((count, code, done) == (4, 32, SEM), "Request arguments")
        name = self.symbols.get("dongle_name", DONGLE)
        require(self.read(intent, "4I") == (name, 1, 0, 0), "Startup intent")
        require(self.read(result, "i") == (-14,), "Initial result")
        require((intent, args, result) == (self.call_stack-56, intent+16, intent+36),
                "Caller-owned request")
        return {"delay": 21, "wait": 0, None: 14}[self.step("post")]

    def delay(self, ticks, *_):
        require(ticks == 1, "Queue backoff")
        self.step("delay")
        self.advance()

    def wait(self, done, timeout, *_):
        expected = 0 if self.events[-1] == "cancel" else 200
        require((done, timeout) == (SEM, expected), "Completion timeout")
        if self.step("wait"):
            self.advance()
            return 1
        return 0

    def cancel(self, target, kind, *_):
        self.check_type(target, kind)
        return 23 if self.step("cancel") else 0

    def release(self, address, *_):
        require(address == SEM and not self.steps, "Release before completion")
        self.events.append("free")


def check_voice_reads(cpu, records):
    """Only the type and a freshly cleared consumption flag may affect dispatch."""
    if cpu.ram_order is None:
        return
    incoming = []
    cleared = False
    for op, address, width, value in cpu.ram_order.events:
        if not CURRENT <= address < CURRENT + 20:
            continue
        if op == "memcpy destination":
            require(address == CURRENT and width == 20, "Partial voice event")
            incoming.append(value)
            cleared = False
        elif op == "write":
            require((address, width, value) == (CURRENT + 1, 1, 0), "Unexpected event mutation")
            cleared = True
        elif op == "read":
            require(width == 1 and (address == CURRENT or (address == CURRENT + 1 and cleared)),
                    "Voice event consumer read stack residue")
        else:
            require((op, address, value) == ("memset", CURRENT, bytes(20)), "Event ring drain")
    require(incoming == records, "Dequeued notification contents")


def dispatch_voice(cpu, dispatcher, owner, callbacks, records):
    for entry in callbacks:
        def record(address, context, *_, callback=entry):
            require((address, context) == (CURRENT, 0), "Voice notification callback ABI")
            cpu.delivery.append((callback, cpu.load(CURRENT, 20)))
        cpu.observe_call(entry, record)

    cpu.write(RUNNING, "I", dispatcher)
    cpu.dispatch(owner, callbacks)
    expected = [(entry, data[:1] + b"\0" + data[2:]) for data in records for entry in callbacks]
    require(cpu.delivery == expected, "Voice notifications in priority order")
    require(cpu.load(CURRENT, 20) == bytes(20), "Dispatcher released the last notification")
    check_voice_reads(cpu, records)


def run_controller_events(pair, idle):
    pair.bind_returns(16, "event_post", 0x1E2A1F8, 0x40, 0x68)
    pair.bind_returns(24, "malloc", 0x1E2E53E, 0x0A)
    usb = pair.address(0x1E01C54, "usb_device_dispatch")
    application = pair.address(0x1E2B18C, "application_event")
    # AppPair stops the dongle transition before its USB registration.
    pair.call("event_register", 0x1E2A152, 2, usb, budget=30000)
    if idle:
        pair.switch(pair.idle, 2)
    event_name = pair.address(0x1E163EA, "event_name")
    dispatcher = pair.call("task_find", 0x14EA, event_name, result=True)
    records = []
    for previous in (bytes(20), b"\xff" * 20, bytes(range(1, 21))):
        for cpu in pair.both:
            cpu.store(cpu.call_stack - 24, previous)
        pair.call("controller_voice_request", 0x1E17F4A, budget=30000)
        records.append(voice_event(previous))
    for cpu, callbacks in zip(pair.both, zip(usb, application, strict=True), strict=True):
        dispatch_voice(cpu, dispatcher, pair.owner, callbacks, records)
    pair.check("Controller event dispatch while idle" if idle else "Controller event dispatch")


def compare_controller_events(elf, app):
    results = Counter()
    coverage = set()
    for idle in (False, True):
        pair = AppPair(elf, app)
        run_controller_events(pair, idle)
        counts, visited = pair.results()
        results.update(counts)
        coverage.update(visited)
    return results, coverage
