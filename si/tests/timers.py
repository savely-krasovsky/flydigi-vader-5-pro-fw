"""High and task timers share a pair of static slots, then use the heap."""

from kernel import LOCK_DEPTH, seed_scheduler
from machine import require
from memory import Stacks

HIGH_TICKS, HIGH, NORMAL, USER = 0x296C, 0x2970, 0x2978, 0x2980
POOL = 0x6E18
SEQUENCE = 0x7310 + 172
HANDLER = 0x1DF0102
WINDOWS = ((HIGH_TICKS, 28), (POOL, 64), (SEQUENCE, 2), (0x4FB8, 12), (0x117A8, 8),
           (0x2F000, 0xF80))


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
