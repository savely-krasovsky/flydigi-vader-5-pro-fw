"""High and task timers share a pair of static slots, then use the heap."""

from addresses import at, field
from board import controller
from kernel import LOCK_DEPTH, RUNNING, seed_scheduler
from machine import VECTORS, require
from memory import Stacks

HIGH_TICKS = at("runtime", "high_ticks")
HIGH = at("runtime", "timers.high")
NORMAL = at("runtime", "timers.normal")
USER = at("runtime", "timers.user")
POOL = at("timer_pool")
SEQUENCE = controller("timer_id")
HANDLER = 0x1DF0102
TIMER_RAM = ((HIGH_TICKS, 28), (POOL, 64), (SEQUENCE, 2), (at("heap_end"), 12),
             (at("free_list"), 8))
WINDOWS = (*TIMER_RAM, (0x2F000, 0xF80))


def timers(device, head):
    head = device.at(head)
    previous, current = head, device.read(head, "I")[0]
    count = 0
    while current != head:
        count += 1
        nxt, prev = device.read(current, "2I")
        require(count <= 100 and prev == previous, "Invalid timer chain")
        yield current
        previous, current = current, nxt
    require(device.read(head + 4, "I")[0] == previous, "Broken timer tail")


def bind_timers(pair, *, callbacks, owners):
    """Resolve the callback and task fields of live BR23 timers.

    A heap-backed timer can leave a copy behind when the task removes it.
    Keep each binding until the allocator reuses the word for another value.
    The two fields can fall on separate, noncontiguous physical pages.
    """
    for head in (HIGH, NORMAL, USER):
        for timer in timers(pair.factory, head):
            callback, = pair.factory.read(timer + field("Timer.callback"), "I")
            action = pair.factory.physical(timer + field("Timer.callback"))
            owner = pair.factory.physical(timer + field("Timer.task"))
            if head == USER:
                pair.bind_pointer(action, "adc_idle")
            elif callback in callbacks:
                pair.bind_pointer(action, callbacks[callback])
            for original, symbol in owners.items():
                pair.bind_pointer(owner, symbol)


def start_adc_timer(pair):
    # The factory specializes the low-priority registration to this ADC callback.
    pair.call("usr_timer_add", 0, pair.address("adc_idle"), 2, 0, stage="timer_user_start")


def setup(device):
    device.start_stacks()
    seed_scheduler(device)
    device.hook(HANDLER, lambda arg, *_: device.events.append(
        (arg, device.read(LOCK_DEPTH, "I")[0])))


class Timers(Stacks):
    def prepare(self):
        setup(self)


READY = controller("timer_ready")
NAME = 0x7200
MESSAGE = NAME + 32


class TaskTimers(Stacks):
    def prepare(self):
        self.start_stacks()
        self.call("mailbox_init")
        self.call("semaphore_create", READY, 0)
        self.launch(b"app_core")
        self.hook(HANDLER, lambda arg, *_: self.events.append(arg))

    def launch(self, name):
        self.write(NAME, "16s", name)
        self.call("task_create", 0x1DF0700, 0, NAME)

    def process(self):
        # Observe one full pass at the blocking boundary of the timer task.
        c = self.cpu
        wait = self.symbols["semaphore_wait"]
        stops = (wait, wait + 0x2000000) if wait < 0x200000 else (wait,)
        for stop in stops:
            c.add_breakpoint(stop)
        try:
            c.set_reg("sp", self.call_stack)
            c.pc = self.symbols["timer_task"]
            self.resume(c.pc, 80000, stops)
            require(c.pc in stops and c.r[0] == self.at(READY), "Timer service wait")
            return c.r[1]
        finally:
            for stop in stops:
                c.del_breakpoint(stop)


TIMER1 = 0x1E0500
PRESCALER = controller("timer_prescaler")
COUNTERS = controller("countdown")
LINE = 5


def start_timer_clock(device, rate):
    device.regs.update(dict.fromkeys(range(TIMER1, TIMER1 + 12, 4), 0))
    device.start_stacks()
    device.call("mailbox_init")
    device.write(at("timer_rate"), "I", rate)
    device.call("sys_timer_init", budget=30000)
    task, = device.read(RUNNING, "I")
    frame, = device.read(task, "I")
    require(device.read(frame, "I") == (device.symbols["timer_task"],),
            "Wrong task entry point")
    require(device.read(VECTORS + LINE * 4, "I") == (device.symbols["timer_clock_irq"],),
            "Wrong Timer 1 vector")
    device.hook(HANDLER, lambda arg, *_: device.events.append(arg))
