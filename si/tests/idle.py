"""Boot the scheduler, delete its first thread and reach the CPU idle instruction."""

from pi32v2_emu import IDLE

from context import Contexts, TASK_ENTRY
from kernel import DEADLINE, DEPTH, RUNNING, SCHEDULER, TICKS
from machine import require
from sleep import POWER

IDLE_HANDLE = 0x2918
NAME = 0x7200


class Startup(Contexts):
    def boot(self):
        self.start_stacks()
        self.start_event()

    def start_event(self):
        self.call(self.symbols.get("mailbox_init", 0x279C))
        self.write(NAME, "12s", b"sys_event")
        self.call(self.symbols.get("task_launch", 0x1E29986), TASK_ENTRY, NAME)
        task, = self.read(RUNNING, "I")
        self.track_task(TASK_ENTRY, task)
        require(self.start(scheduler=True) == task, "Highest priority task")
        require(self.read(SCHEDULER, "I") == (len(self.entries) + 1,), "Missing idle task")

    def track_task(self, entry, task):
        self.entries[entry] = task
        self.cpu.add_breakpoint(entry)
        words, = self.read(task + 4, "I")
        base, = self.read(task + 64, "I")
        self.tops[task] = base + words * 4

    def exit_task(self):
        c = self.cpu
        c.set_reg("rets", c.pc)
        c.set_reg(0, NAME)
        c.pc = self.symbols.get("task_delete", 0x248A)
        self.resume(c.pc, 50000, self.entries, allow_idle=True)
        require(c.status == IDLE, "Did not idle after self deletion")
        task, = self.read(IDLE_HANDLE, "I")
        require(self.read(RUNNING, "I") == (task,), "Idle task not running")
        require(self.read(SCHEDULER, "I") == (1,), "Task not reclaimed")
        require(self.load(task + 8, 5) == b"IDLE\0", "Idle task name")
        require(self.read(task + 4, "I") == (256,), "Idle stack size")

    def wake_before_deadline(self):
        # With one tick left, service the watchdog and skip sleep preparation.
        now, = self.read(TICKS, "I")
        self.write(DEADLINE, "I", (now + 1) & 0xFFFFFFFF)
        self.write(POWER + 20, "I", 0xFFFFFFFF)
        self.p33.regs[0x80] = 0
        self.resume(self.cpu.pc, 5000, self.entries, allow_idle=True)
        require(self.cpu.status == IDLE and self.read(DEPTH, "I") == (0,), "Short idle resume")
        require(self.read(POWER + 20, "I") == (0xFFFFFFFF,), "Unexpected sleep attempt")
        require(self.p33.regs[0x80] & 64, "Short idle watchdog clear")
        self.write(DEADLINE, "I", 0xFFFFFFFF)

    def wake(self):
        # The idle task tries to sleep. No power clients are registered yet.
        self.write(POWER + 20, "I", 0xFFFFFFFF)
        self.resume(self.cpu.pc, 5000, self.entries, allow_idle=True)
        require(self.cpu.status == IDLE and self.read(DEPTH, "I") == (0,), "Idle resume")
        require(self.read(POWER + 20, "I") == (0,), "Missing sleep attempt")
        require(self.p33.regs[0x80] & 64, "Missing watchdog clear")
