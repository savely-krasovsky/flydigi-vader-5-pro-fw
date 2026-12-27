"""Enter scheduled tasks through the target's RTI and SWI 0 paths."""

from pi32v2_emu import IDLE

from kernel import RUNNING, seed_scheduler
from machine import IRQ_CONTROL, IRQ_STACK, OK, RETURN, STACK, VECTORS, require
from memory import PAGE, Stacks

TICK = 3
SWITCH = 60
TIMER = 0x10F0EC
RATE = 0x119A4
ELAPSED = 0x11968
JIFFIES = 0x2968
TASK_ENTRY = 0x1DF0000


class Contexts(Stacks):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.regs.update({address: 0 for address in (*range(TIMER, TIMER + 12, 4),
                                                     *range(IRQ_CONTROL, IRQ_CONTROL + 32, 4))})
        self.entries = {}
        self.tops = {}
        self.write(RATE, "3I", 96000000, 48000000, 24000000)

    def mmio(self, address, width, write, value):
        result = super().mmio(address, width, write, value)
        if write and IRQ_CONTROL <= address < IRQ_CONTROL + 32:
            for slot in range(8):
                flags = value >> (4 * slot)
                self.cpu.irq_config(2 * (address - IRQ_CONTROL) + slot, flags & 1, flags >> 1 & 7)
        return result

    def prepare(self, priorities=(0, 2, 2), sizes=(5, 7, 10)):
        self.start_stacks()
        self.tasks = seed_scheduler(self, priorities)
        for i, (task, pages) in enumerate(zip(self.tasks, sizes, strict=True)):
            base = self.call(self.symbols.get("stack_allocate", 0x1E2E54A), pages * PAGE)
            entry = TASK_ENTRY + i * 2
            self.entries[entry] = task
            self.cpu.add_breakpoint(entry)
            top = self.tops[task] = base + pages * PAGE
            sp = self.call(self.symbols.get("stack_prepare", 0x1E2E6CC), top - 4, entry)
            self.write(task, "II", sp, pages * PAGE // 4)
            self.write(task + 64, "I", base)

    def start(self, *, scheduler=False):
        c = self.cpu
        c.irq_setup(VECTORS, SWITCH)
        c.set_reg("icfg", 0x300)
        c.set_reg("sp", STACK)
        c.set_reg("ssp", IRQ_STACK)
        c.set_reg("rets", RETURN)
        if scheduler:
            c.pc = self.symbols["scheduler_start"] if self.symbols else 0x27A8
        else:
            c.pc = self.symbols["context_start"] if self.symbols else 0x1E2EC8A
        self.resume(c.pc, 30000, self.entries)
        for number, name, pc in ((TICK, "tick_irq", 0x1E2E96C), (SWITCH, "context_irq", 0xF52)):
            require(self.read(VECTORS + number * 4, "I") == (self.symbols.get(name, pc),),
                    f"Wrong {name} vector")
        return self.at_task()

    def at_task(self):
        c = self.cpu
        current, = self.read(RUNNING, "I")
        require(c.pc in self.entries and self.entries[c.pc] == current, "Wrong task PC")
        require(c.get_reg("sp") == self.tops[current], "Task stack not restored")
        require(c.get_reg("ssp") == IRQ_STACK and c.get_reg("icfg") == 0x300, "IRQ state")
        require(c.get_reg("swi_pending") == 0, "SWI still pending")
        return current

    def resume_task(self, budget, allow_idle):
        self.resume(self.cpu.pc, budget, self.entries, allow_idle=allow_idle)
        if allow_idle and self.cpu.status == IDLE:
            return None
        return self.at_task()

    def tick(self, *, allow_idle=False):
        c = self.cpu
        c.irq_line(TICK, 1)
        count = c.get_reg("irq_entries")
        self.run(1)
        c.irq_line(TICK, 0)
        require(c.status == OK and c.get_reg("irq_entries") == count + 1, "Tick not delivered")
        return self.resume_task(20000, allow_idle)

    def invoke(self, name, address, *args, allow_idle=False):
        """Return to a task boundary, possibly in a different task."""
        c = self.cpu
        c.set_reg("rets", c.pc)
        for i, value in enumerate(args):
            c.set_reg(i, value)
        c.pc = self.symbols.get(name, address)
        return self.resume_task(30000, allow_idle)
