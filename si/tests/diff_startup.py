"""Boot from the loader, enter the kernel and dispatch real task frames."""

from collections import Counter

from diff_boot import PARAMETERS
from diff_clock import ClockPort
from diff_reset import load_image, reset
from kernel import READY, RUNNING, SCHEDULER
from machine import DATA, IRQ_STACK, OK, VECTORS, require
from memory import BASE, POOL_WINDOWS, STACKS, TABLE, VALID
from p33 import WRITE

KEY = 0x101044
FLASH_END = 0x101070


def startup_io(factory, linked):
    """The debug unit must stop fetching code where each RAM copy begins."""
    limit = linked.symbols["__ram_load"]
    write = (FLASH_END, 4, True, DATA)
    require(factory.regs[FLASH_END] == DATA and write in factory.io, "Factory flash limit")
    expected = [(FLASH_END, 4, True, limit) if event == write else event for event in factory.io]
    return expected, {**factory.regs, FLASH_END: limit}


class Startup(ClockPort):
    split_startup = False

    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys((0x1E00C0, 0x101040, KEY, 0x101050, 0x101054, 0x101058,
                                        0x10105C, FLASH_END, 0x101074, 0x10F0D0, 0x10F0D8,
                                        0x10F0DC, 0x10F1C0), 0))
        self.cpu.mmu(BASE, 0x30000, TABLE, 7, VALID, VALID-1)
        self.cpu.irq_setup(VECTORS, 60)

    def mmio(self, address, width, write, value):
        if address == KEY and write:
            require(value == 0xE7, "Debug register key")
            value = self.regs[address] ^ 1
        return super().mmio(address, width, write, value)

    def loader(self):
        image = PARAMETERS+32
        self.write(image+8, "IBB", 0x6000, 3, 2)
        self.write(PARAMETERS, "IIIHH8s", image, 0xC0000, 0x1FC0000, 0x1234, 0x3210, b"abcdefgh")

    def boot(self):
        self.loader()
        kernel = self.symbols.get("kernel_start", 0x1E2BC8A)
        reset(self, kernel)
        self.cpu.del_breakpoint(kernel)
        for name, address, task in (("timer_task", 0x1E2A9D4, b"systimer"),
                                    ("app_core", 0x1E2BFA4, b"app_core")):
            target = self.symbols.get(name, address)
            self.cpu.add_breakpoint(target)
            require(self.resume(self.cpu.pc, 400000, (target,)) == target, f"Dispatch {name}")
            self.cpu.del_breakpoint(target)
            current, = self.read(RUNNING, "I")
            require(self.load(current+8, 12).split(b"\0")[0] == task, f"Running {task}")
            require(self.cpu.get_reg("ssp") == IRQ_STACK, "System stack after dispatch")
        require(self.regs[KEY] == 0, "Debug window left open")
        require(self.load(0, 64) == b"\xff"*64, "Null page guard")
        for guard in (0x61A0, IRQ_STACK):
            require(self.load(guard, 16) == b"\x5a"*16, "Interrupt stack guard")
        for line, name, address in ((1, "fault_entry", 0xD4C), (3, "tick_irq", 0x1E2E96C),
                                    (5, "timer_clock_irq", 0x1E0CAAC), (60, "context_irq", 0xF52)):
            require(self.read(VECTORS+4*line, "I") == (self.symbols.get(name, address),), name)

    def p33_access(self, op, address, value):
        if op == WRITE and address == 0xA0 and value & 16:
            self.events.append("reset")
        else:
            super().p33_access(op, address, value)

    def idle_failure(self):
        """Leave both existing tasks ready but refuse the idle task control block."""
        from pi32v2_emu import IDLE

        from idle import IDLE_HANDLE
        from kernel import LOCK_DEPTH

        self.loader()
        core = self.cpu
        kernel = self.symbols.get("kernel_start", 0x1E2BC8A)
        reset(self, kernel)
        core.del_breakpoint(kernel)
        scheduler = self.symbols.get("scheduler_start", 0x27A8)
        stops = scheduler, scheduler+0x2000000
        for pc in stops:
            core.add_breakpoint(pc)
        require(self.resume(kernel, 400000, stops) in stops, "Scheduler startup")
        for pc in stops:
            core.del_breakpoint(pc)
        require(self.read(SCHEDULER, "I") == (2,) and self.read(LOCK_DEPTH, "I") == (0,),
                "Expected timer and application tasks")
        original = self.load(SCHEDULER, 56)
        stacks = self.load(STACKS, 204)

        def deny(size, *_):
            require(self.read(STACKS+200, "B") == (3,), "Idle stack was not reserved")
            self.events.append(size)
            return 0

        self.hook(self.symbols.get("heap_allocate", 0x1E2E342), deny)
        self.resume(core.pc, 100000, allow_idle=True)
        require(core.status == IDLE and self.events == [92], "Failed idle task startup")
        # Resume after IDLE once to check the back edge in kernel_start.
        wait = core.pc
        require(self.run(2) == 2 and core.status == IDLE and core.pc == wait,
                "Kernel must keep waiting")
        require(self.load(STACKS, 204) == stacks and self.load(SCHEDULER, 56) == original and
                self.read(IDLE_HANDLE, "I") == (0,), "Published a failed idle task")
        # The factory executes one extra unlock on this failure path.
        require(self.read(LOCK_DEPTH, "I") == (0xFFFFFFFF,), "Kernel fallback lock depth")

    def exception(self):
        require(not self.events, "Unexpected reset during startup")
        handler, = self.read(VECTORS+4, "I")
        core = self.cpu
        core.irq_line(1, 1)
        entries = core.get_reg("irq_entries")
        self.run(1)
        core.irq_line(1, 0)
        require(core.status == OK and core.get_reg("irq_entries") == entries+1, "Exception entry")
        spin = handler+16
        core.add_breakpoint(spin)
        self.resume(handler, 8000, (spin,))
        require(core.pc == spin and self.run(1) == 1 and core.pc == spin, "Exception wait loop")
        require(self.events == ["reset"], "Processor reset")
        require(core.get_reg("sp") == IRQ_STACK-24*4, "Exception frame")


def compare(elf, app):
    visited = set()
    for status in (0, 0x80):
        factory, rebuilt = Startup(app=app), Startup(elf=elf)
        load_image(rebuilt, elf)
        for cpu in (factory, rebuilt):
            cpu.p33.regs[0x31] = status
            cpu.boot()
            cpu.exception()
        for start, size in (*POOL_WINDOWS, (STACKS, 204), (SCHEDULER, 56), (READY, 268), (0x6D3C, 80)):
            require(factory.load(start, size) == rebuilt.load(start, size), f"Startup RAM {start:#x}")
        require(startup_io(factory, rebuilt) == (rebuilt.io, rebuilt.regs), "Startup registers")
        visited.update(factory.coverage())
    factory, rebuilt = Startup(app=app), Startup(elf=elf)
    load_image(rebuilt, elf)
    for cpu in (factory, rebuilt):
        cpu.idle_failure()
    require(startup_io(factory, rebuilt) == (rebuilt.io, rebuilt.regs), "Fallback registers")
    for start, size in (*POOL_WINDOWS, (STACKS, 204), (SCHEDULER, 56), (READY, 268)):
        require(factory.load(start, size) == rebuilt.load(start, size), f"Fallback RAM {start:#x}")
    visited.update(factory.coverage())
    return Counter(kernel_start=3, fault_entry=2), visited
