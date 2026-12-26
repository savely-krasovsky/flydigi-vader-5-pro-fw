"""Follow application selection, message dispatch and charger events."""

from collections import Counter
from struct import pack

from board import CONTROLLER
from diff_adc import Conversions
from diff_event import EventPort, EVENT
from diff_memory import MemoryPair
from diff_reset import load_image
from diff_tasks import NAME
from diff_user_config import RANDOM, check
from events import CURRENT, DISPATCHER
from kernel import RUNNING
from machine import require

APPS, ACTIVE, LOCK = 0x4F74, 0x293C, CONTROLLER+2284
DONGLE, IDLE = 0x1E146AA, 0x1E1639C
INTENT, SEM, RESULT = 0x18080, 0x180A0, 0x18100
CHARGE = CONTROLLER+336
WINDOWS = ((APPS, 64), (ACTIVE, 8), (LOCK, 80), (CHARGE, 4))


class AppBoot(Conversions):
    def exchange(self, byte):
        if self.selected_bytes == [(1, False, 5)]:
            self.responses = None
        return super().exchange(byte)

    def start(self):
        self.regs[RANDOM] = 0x12345678
        self.samples = iter([584]*10 + [375]*10)
        self.boot()
        target = self.symbols.get("dongle_transition", 0x1E034D2)
        self.cpu.add_breakpoint(target)
        self.resume(self.cpu.pc, 1800000, (target,))
        require(self.cpu.pc == target and self.cpu.r[:3] == [APPS, 0, 0], "Create dongle")


def compare_boot(elf, app):
    a, b = AppBoot(app=app), AppBoot(elf=elf)
    load_image(b, elf)
    for cpu in (a, b):
        cpu.start()
    check(a, b)
    for start, size in (*WINDOWS, (DISPATCHER, 36)):
        require(a.load(start, size) == b.load(start, size), f"Application RAM {start:#x}")
    require(a.io == b.io and a.regs == b.regs and a.cycles == b.cycles, "Application I/O")
    return Counter(app_core=1), a.coverage()


class AppPort(EventPort):
    def __init__(self, **options):
        super().__init__(**options)
        self.fail = None
        self.hook(self.symbols.get("dongle_transition", 0x1E034D2), self.transition)

    def transition(self, app, state, intent, _):
        require(app == APPS, "Application handle")
        action = self.read(intent+4, "I")[0] if intent else None
        self.events.append((state, action))
        return 17 if self.fail == state else 0


class AppPair(MemoryPair):
    def __init__(self, elf, app):
        super().__init__(elf, app, (*WINDOWS, (DISPATCHER, 36), (CURRENT, 20)), AppPort)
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
        self.queue, = self.factory.read(DISPATCHER+16, "I")

    def check(self, name):
        super().check(name)
        require(self.factory.events == self.rebuilt.events, f"{name}: application callbacks")

    def switch(self, name, action, expected=0, fail=None):
        for cpu in self.both:
            cpu.write(INTENT, "4I", name, action, 0, 0)
            cpu.fail = fail
        result = self.call("application_switch", 0x1E2B1B8, INTENT, result=True, budget=30000)
        require(result == (expected & 0xFFFFFFFF), f"Switch result {result:#x}")


def compare(elf, app):
    pair = AppPair(elf, app)
    for kind, source, code in [(1, 0, 0), (4, 0, 4), *((4, 0x43484700, i) for i in range(8))]:
        data = pack("<B3xI B11x", kind, source, code)
        for cpu in pair.both:
            cpu.store(EVENT, data)
        pair.call("application_event", 0x1E2B18C, EVENT, 0, budget=30000)
        size = pair.call("event_dequeue", 0x1E2A4C4, pair.queue, result=True)
        if source and code in (3, 4):
            require(size == 20, "OTG event")
            require(pair.factory.read(CURRENT, "B3xIB3xI") ==
                    (4, 0x4F544700, 3 if code == 3 else 2, 0x1E16398), "OTG notification")
        else:
            require(size == 0, "Unrelated event")
    pair.switch(DONGLE, 1)
    pair.switch(0, 1, -22)
    pair.switch(IDLE, 2, 17, fail=2)
    pair.switch(IDLE, 2)
    pair.call("application_event", 0x1E2B18C, EVENT, 0)
    pair.switch(DONGLE, 1, 17, fail=3)
    pair.switch(DONGLE, 1)
    pair.switch(0, 0xA1B2C01)
    pair.switch(0, 0xA1B2C00)
    pair.switch(0, 0xA1B2C00)
    pair.switch(0, 0xA1B2C00, -22)
    pair.switch(DONGLE, 1, 17, fail=0)
    pair.switch(DONGLE, 1)
    pair.call("semaphore_create", 0x2424, SEM, 0)
    for cpu in pair.both:
        cpu.write(EVENT, "5I", 0x400001, 32, INTENT, SEM, RESULT)
    pair.call("application_message", 0x1E2B41A, EVENT)
    for cpu in pair.both:
        require(cpu.read(SEM+56, "I") == (1,) and cpu.read(RESULT, "I") == (0,), "Completion")
    return pair.results()
