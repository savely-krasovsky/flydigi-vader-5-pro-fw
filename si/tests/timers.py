"""High and task timers share a pair of static slots, then use the heap."""

from kernel import LOCK_DEPTH, seed_scheduler
from machine import require
from memory import Stacks

HIGH_TICKS, HIGH, NORMAL, USER = 0x296C, 0x2970, 0x2978, 0x2980
POOL = 0x6E18
SEQUENCE = 0x7310 + 172
HANDLER = 0x1DF0102
TIMER_RAM = ((HIGH_TICKS, 28), (POOL, 64), (SEQUENCE, 2), (0x4FB8, 12), (0x117A8, 8))
WINDOWS = (*TIMER_RAM, (0x2F000, 0xF80))


def timers(device, head):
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
            callback, = pair.factory.read(timer+8, "I")
            action = pair.factory.physical(timer+8)
            owner = pair.factory.physical(timer+16)
            if head == USER:
                pair.bind_pointer(action, 0x1E0C19E, "user_tick")
            elif callback in callbacks:
                pair.bind_pointer(action, callback, callbacks[callback])
            for original, symbol in owners.items():
                pair.bind_pointer(owner, original, symbol)


def setup(device):
    device.start_stacks()
    seed_scheduler(device)
    device.hook(HANDLER, lambda arg, *_: device.events.append((arg, device.read(LOCK_DEPTH, "I")[0])))


class Timers(Stacks):
    def prepare(self):
        setup(self)


READY = 0x7310 + 2364
NAME = 0x7200
MESSAGE = NAME + 32


class TaskTimers(Stacks):
    def prepare(self):
        self.start_stacks()
        self.call(self.symbols.get("mailbox_init", 0x279C))
        self.call(self.symbols.get("semaphore_create", 0x2424), READY, 0)
        self.launch(b"app_core")
        self.hook(HANDLER, lambda arg, *_: self.events.append(arg))

    def launch(self, name):
        self.write(NAME, "16s", name)
        self.call(self.symbols.get("task_launch", 0x1E29986), 0x1DF0700, NAME)

    def process(self):
        # Observe one full pass at the blocking boundary of the timer task.
        c = self.cpu
        wait = self.symbols.get("semaphore_wait", 0x2442)
        stops = (wait, wait + 0x2000000) if wait < 0x200000 else (wait,)
        for stop in stops:
            c.add_breakpoint(stop)
        try:
            c.set_reg("sp", self.call_stack)
            c.pc = self.symbols.get("timer_task", 0x1E2A9D4)
            self.resume(c.pc, 80000, stops)
            require(c.pc in stops and c.r[0] == READY, "Timer service wait")
            return c.r[1]
        finally:
            for stop in stops:
                c.del_breakpoint(stop)


TIMER1 = 0x1E0500
PRESCALER = 0x7310 + 972
COUNTERS = 0x7310 + 388
LINE = 5


def start_timer_clock(device, rate):
    from context import RATE
    from kernel import RUNNING
    from machine import VECTORS

    device.regs.update(dict.fromkeys(range(TIMER1, TIMER1 + 12, 4), 0))
    device.start_stacks()
    device.call(device.symbols.get("mailbox_init", 0x279C))
    device.write(RATE + 8, "I", rate)
    device.call(device.symbols.get("timer_clock_start", 0x1E2A85A), budget=30000)
    task, = device.read(RUNNING, "I")
    frame, = device.read(task, "I")
    require(device.read(frame, "I") == (device.symbols.get("timer_task", 0x1E2A9D4),),
            "Wrong task entry point")
    require(device.read(VECTORS + LINE * 4, "I") == (device.symbols.get("timer_clock_irq", 0x1E0CAAC),),
            "Wrong Timer 1 vector")
    device.hook(HANDLER, lambda arg, *_: device.events.append(arg))
