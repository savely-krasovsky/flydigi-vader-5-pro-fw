"""Follow application selection, message dispatch and charger events."""

from collections import Counter
from struct import pack

from addresses import at, field, size
from app_stages import isolate_app_core
from board import controller
from events import CURRENT, DISPATCHER, EVENT_SIZE, voice_event
from kernel import RUNNING
from machine import Machine, require
from test_diff_adc import Conversions
from test_diff_board_start import compare_io
from test_diff_event import EVENT, EventPair, EventPort
from test_diff_kernel import KernelPair
from test_diff_reset import load_image
from test_diff_tasks import NAME
from test_diff_user_config import RANDOM, check

APPS, ACTIVE, LOCK = at("app_begin"), at("head"), controller("app_lock")
IDLE = at("idle_app_name")
INTENT, SEM, RESULT = 0x18080, 0x180A0, 0x18100
CHARGE = controller("charge_status")
WINDOWS = ((APPS, 64), (ACTIVE, 8), (LOCK, size("Queue")), (CHARGE, 4))


class AppBoot(Conversions):
    def start(self):
        self.regs[RANDOM] = 0x12345678
        self.samples = iter([584]*10 + [375]*10)
        self.boot()
        target = self.symbols["dongle_transition"]
        self.cpu.add_breakpoint(target)
        self.resume(self.cpu.pc, 1800000, (target,))
        dongle = self.symbols["dongle_app"]
        require(self.cpu.pc == target and self.cpu.r[:3] == [dongle, 0, 0], "Create dongle")


def bind_applications(pair):
    # The registry contains pointers to flash. Check the names and both
    # function slots as well as the pointers to the two operations tables.
    def bind(entry, text, name, ops, transition, event):
        label = pair.bind_pointer(entry + field("Application.name"), name)
        table = pair.bind_pointer(entry + field("Application.ops"), ops)
        handlers = zip(pair.address(transition), pair.address(event), strict=True)
        for cpu, address, vtable, callbacks in zip(pair.both, label, table, handlers, strict=True):
            require(cpu.load(address, len(text)) == text, "Application name")
            require(cpu.read(vtable, "2I") == callbacks, "Application operations")
        return label

    dongle = bind(at("dongle_app"), b"dongle\0", "dongle_name", "dongle_ops",
                  "dongle_transition", "dongle_event")
    idle = bind(at("idle_app"), b"idle\0", "idle_app_name", "idle_app_ops",
                "idle_transition", "idle_event")
    return dongle, idle


def test_boot(elf, app):
    pair = KernelPair(elf, app, (*WINDOWS, (DISPATCHER, size("EventDispatcher"))), AppBoot)
    bind_applications(pair)
    a, b = pair.both
    load_image(b, elf)
    for cpu in (a, b):
        cpu.start()
    check(a, b)
    pair.check("Application boot")
    compare_io(a, b, "Application I/O")
    return Counter(app_core=1), a.coverage()


class AppPort(EventPort):
    watched = ((CURRENT, size("SystemEvent")),)

    def __init__(self, **options):
        super().__init__(**options)
        self.fail = None
        self.redirect = False
        self.hook("dongle_transition", self.transition)

    watch_charge = False

    def run(self, count):
        if not self.watch_charge:
            return super().run(count)
        steps = super().run(1)
        if self.cpu.pc == self.symbols["event_post"]:
            self.status_at_post, = self.read(CHARGE, "I")
            self.watch_charge = False
        return steps

    def transition(self, app, state, intent, _):
        require(app == self.symbols["dongle_app"], "Application handle")
        action = self.read(intent + field("Intent.action"), "I")[0] if intent else None
        if self.redirect:
            self.write(EVENT+16, "I", RESULT+4)
        self.events.append((state, action))
        return 17 if self.fail == state else 0


class AppPair(EventPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, (*WINDOWS, (DISPATCHER, size("EventDispatcher")),
                                    (CURRENT, size("SystemEvent"))), AppPort)
        self.dongle, self.idle = bind_applications(self)
        # A local SystemEvent is copied into the queue and read into CURRENT.
        self.otg = self.bind_pointer(at("current_event", "device.value"), "otg_port")
        self.call("mailbox_init")
        for cpu in self.both:
            cpu.write(NAME, "12s", b"app_core")
        self.call("task_create", 0x1DF0000, 0, NAME, budget=40000)
        owner = self.call("xTaskGetHandle", NAME, result=True)
        self.call("event_start", result=True, budget=30000)
        for cpu in self.both:
            cpu.write(RUNNING, "I", owner)
            isolate_app_core(cpu)
        self.call("app_task_init", budget=50000)
        require(self.factory.events == [(0, None), (1, 1)], "Initial dongle transition")
        self.owner = owner
        self.queue, = self.factory.read(at("events", "queue"), "I")

    def check(self, name):
        super().check(name)
        require(self.factory.events == self.rebuilt.events, f"{name}: application callbacks")

    def switch(self, name, action, expected=0, fail=None):
        for cpu, address in zip(self.both, name or (0, 0), strict=True):
            cpu.write(INTENT, "4I", address, action, 0, 0)
            cpu.fail = fail
        result = self.call("__start_app", INTENT, result=True, budget=30000)
        require(result == (expected & 0xFFFFFFFF), f"Switch result {result:#x}")


def test_application(elf, app):
    pair = AppPair(elf, app)
    charger = 0x43484700
    statuses = (1, 2, 4, 3, 5, 6)

    def notify(kind, source, code, *, idle=False):
        handled = not idle and kind == 4 and source == charger
        initial = 0x55aa55aa
        data = pack("<B3xI B11x", kind, source, code)
        for cpu in pair.both:
            cpu.store(EVENT, data)
            cpu.write(CHARGE, "I", initial)
            cpu.watch_charge = handled and code in (3, 4)
        pair.call("app_core_event_handler", EVENT, 0, budget=30000)
        expected = statuses[code] if code < len(statuses) else 7
        require(pair.factory.read(CHARGE, "I") == ((expected if handled else initial),),
                "Charger status")
        size = pair.call("cbuf_read", pair.queue, CURRENT, EVENT_SIZE, result=True)
        if handled and code in (3, 4):
            require(size == 20, "OTG event")
            for cpu, port in zip(pair.both, pair.otg, strict=True):
                expected = pack("<B3xIB3xI4x", 4, 0x4F544700, 3 if code == 3 else 2, port)
                status = 3 if code == 3 else initial
                require(not cpu.watch_charge and cpu.status_at_post == status,
                        "Charger status at OTG notification")
                require(cpu.load(port, 4) == b"s:0\0", "OTG port name")
                require(cpu.load(CURRENT, size) == expected, "Complete OTG event with padding")
        else:
            require(size == 0, "Unexpected OTG event")

    notify(1, charger, 3)
    notify(4, 0, 4)
    for code in range(256):
        notify(4, charger, code)
    pair.switch(pair.dongle, 1)
    pair.switch(0, 1, -22)
    pair.switch(pair.idle, 2, 17, fail=2)
    pair.switch(pair.idle, 2)
    # The same charger events must leave the status and the OTG queue alone in idle.
    for code in (3, 4):
        notify(4, charger, code, idle=True)
    pair.switch(pair.dongle, 1, 17, fail=3)
    pair.switch(pair.dongle, 1)
    pair.switch(0, 0xA1B2C01)
    pair.switch(0, 0xA1B2C00)
    pair.switch(0, 0xA1B2C00)
    pair.switch(0, 0xA1B2C00, -22)
    pair.switch(pair.dongle, 1, 17, fail=0)
    pair.switch(pair.dongle, 1)
    pair.call("os_sem_create", SEM, 0)
    for cpu in pair.both:
        cpu.write(EVENT, "5I", 0x400001, 32, INTENT, SEM, RESULT)
    pair.call("app_core_msg_handler", EVENT)
    for cpu in pair.both:
        require(cpu.read(SEM + field("Queue.count"), "I") == (1,), "Completion")
        require(cpu.read(RESULT, "I") == (0,), "Completion result")
    # The dispatcher fetches the completion address after the transition.
    for cpu in pair.both:
        cpu.write(RESULT, "II", 5, 7)
        cpu.redirect = True
    pair.call("app_core_msg_handler", EVENT)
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
    """Submit the startup intent outside app_core with scripted scheduler replies."""

    SEQUENCE = controller("app_sequence")

    def __init__(self, **options):
        super().__init__(**options)
        services = (
            ("os_mutex_create", lambda *_: 0),
            ("register_sys_event_handler", lambda *_: 1),
            ("os_current_task", lambda *_: self.symbols["idle_app_name"]),
            ("malloc", lambda size, *_: SEM if size == 80 else 0),
            ("os_sem_create", lambda *_: 0),
            ("os_taskq_post_type", self.post),
            ("os_time_dly", self.delay),
            ("os_sem_pend", self.wait),
            ("os_taskq_del_type", self.cancel),
            ("free", self.release),
        )
        for name, callback in services:
            self.hook(name, callback)

    def start(self, steps):
        self.steps = list(steps)
        self.sequence = 0xFFFE
        self.write(self.SEQUENCE, "H", self.sequence)
        self.call("app_task_init" if self.factory else "app_main")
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
        name = self.symbols["dongle_name"]
        require(self.read(intent, "4I") == (name, 1, 0, 0), "Startup intent")
        require(self.read(result, "i") == (-14,), "Initial result")
        sp = self.cpu.get_reg("sp")
        require(all(sp <= address < self.call_stack for address in (intent, args, result)),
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
    current, consumed = cpu.at(CURRENT), cpu.at(at("current_event", "consumed"))
    incoming = []
    cleared = False
    for op, address, width, value in cpu.watch.events:
        if not current <= address < current + 20:
            continue
        if op == "memcpy destination":
            require(address == current and width == 20, "Partial voice event")
            incoming.append(value)
            cleared = False
        elif op == "write":
            require((address, width, value) == (consumed, 1, 0), "Unexpected event mutation")
            cleared = True
        elif op == "read":
            require(width == 1 and (address == current or address == consumed and cleared),
                    "Voice event consumer read stack residue")
        else:
            require((op, address, value) == ("memset", current, bytes(20)), "Event ring drain")
    require(incoming == records, "Dequeued notification contents")


def dispatch_voice(cpu, dispatcher, owner, callbacks, records):
    for entry in callbacks:
        def record(address, context, *_, callback=entry):
            require((address, context) == (cpu.at(CURRENT), 0), "Voice notification callback ABI")
            cpu.delivery.append((callback, cpu.load(CURRENT, 20)))
        cpu.observe_call(entry, record)

    cpu.write(RUNNING, "I", dispatcher)
    cpu.dispatch(owner, callbacks)
    expected = [(entry, data[:1] + b"\0" + data[2:]) for data in records for entry in callbacks]
    require(cpu.delivery == expected, "Voice notifications in priority order")
    require(cpu.load(CURRENT, 20) == bytes(20), "Dispatcher released the last notification")
    check_voice_reads(cpu, records)


def run_controller_events(pair, idle):
    usb = pair.address("usb_device_dispatch")
    application = pair.address("app_core_event_handler")
    # AppPair stops the dongle transition before its USB registration.
    pair.call("register_sys_event_handler", 255, 2, 0, usb, budget=30000)
    if idle:
        pair.switch(pair.idle, 2)
    event_name = pair.address("event_name")
    dispatcher = pair.call("xTaskGetHandle", event_name, result=True)
    records = []
    for previous in (bytes(20), b"\xff" * 20, bytes(range(1, 21))):
        for cpu in pair.both:
            cpu.store(cpu.call_stack - 24, previous)
        pair.call("controller_voice_request", budget=30000)
        records.append(voice_event(previous))
    for cpu, callbacks in zip(pair.both, zip(usb, application, strict=True), strict=True):
        dispatch_voice(cpu, dispatcher, pair.owner, callbacks, records)
    pair.check("Controller event dispatch while idle" if idle else "Controller event dispatch")


def test_controller_events(elf, app):
    results = Counter()
    coverage = set()
    for idle in (False, True):
        pair = AppPair(elf, app)
        run_controller_events(pair, idle)
        counts, visited = pair.results()
        results.update(counts)
        coverage.update(visited)
    return results, coverage
