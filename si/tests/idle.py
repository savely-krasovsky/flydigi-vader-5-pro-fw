"""Boot the scheduler, delete its first thread and reach the CPU idle instruction."""

from pi32v2_emu import IDLE

from addresses import at, field
from context import Contexts, TASK_ENTRY
from kernel import DEADLINE, DEPTH, RUNNING, SCHEDULER, TICKS
from machine import require

IDLE_HANDLE = at("xIdleTaskHandle")
NAME = 0x7200


class Startup(Contexts):
    def boot(self):
        self.start_stacks()
        self.start_task(b"sys_event")

    def start_task(self, name):
        self.call("mailbox_init")
        self.write(NAME, "12s", name)
        self.call("task_create", TASK_ENTRY, 0, NAME)
        task, = self.read(RUNNING, "I")
        self.track_task(TASK_ENTRY, task)
        require(self.start(scheduler=True) == task, "Highest priority task")
        require(self.read(SCHEDULER, "I") == (len(self.entries) + 1,), "Missing idle task")

    def track_task(self, entry, task):
        self.entries[entry] = task
        self.cpu.add_breakpoint(entry)
        words, = self.read(task + field("Task.stack_words"), "I")
        base, = self.read(task + field("Task.stack"), "I")
        self.tops[task] = base + words * 4

    def exit_task(self):
        c = self.cpu
        c.set_reg("rets", c.pc)
        c.set_reg(0, NAME)
        c.pc = self.symbols["os_task_del"]
        self.resume(c.pc, 50000, self.entries, allow_idle=True)
        require(c.status == IDLE, "Did not idle after self deletion")
        task, = self.read(IDLE_HANDLE, "I")
        require(self.read(RUNNING, "I") == (task,), "Idle task not running")
        require(self.read(SCHEDULER, "I") == (1,), "Task not reclaimed")
        require(self.load(task + field("Task.name"), 5) == b"IDLE\0", "Idle task name")
        require(self.read(task + field("Task.stack_words"), "I") == (256,), "Idle stack size")

    def wake_before_deadline(self):
        # With one tick left, service the watchdog and skip sleep preparation.
        now, = self.read(TICKS, "I")
        self.write(DEADLINE, "I", (now + 1) & 0xFFFFFFFF)
        self.write(at("power", "duration"), "I", 0xFFFFFFFF)
        self.p33.regs[0x80] = 0
        self.resume(self.cpu.pc, 5000, self.entries, allow_idle=True)
        require(self.cpu.status == IDLE and self.read(DEPTH, "I") == (0,), "Short idle resume")
        require(self.read(at("power", "duration"), "I") == (0xFFFFFFFF,),
                "Unexpected sleep attempt")
        require(self.p33.regs[0x80] & 64, "Short idle watchdog clear")
        self.write(DEADLINE, "I", 0xFFFFFFFF)

    def wake(self):
        # The idle task tries to sleep. No power clients are registered yet.
        self.write(at("power", "duration"), "I", 0xFFFFFFFF)
        self.p33.regs[0x80] = 0
        self.resume(self.cpu.pc, 5000, self.entries, allow_idle=True)
        require(self.cpu.status == IDLE and self.read(DEPTH, "I") == (0,), "Idle resume")
        require(self.read(at("power", "duration"), "I") == (0,), "Missing sleep attempt")
        require(self.p33.regs[0x80] & 64, "Missing watchdog clear")
