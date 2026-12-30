"""Boot from the loader, enter the kernel and dispatch real task frames."""

from collections import Counter
from functools import partial

from pi32v2_emu import IDLE

from addresses import at, field, size
from idle import IDLE_HANDLE
from kernel import LOCK_DEPTH, RUNNING, SCHEDULER, SCHEDULER_DATA, SCHEDULER_RAM
from machine import DATA, OK, VECTORS, require
from memory import BASE, MMU, POOL_WINDOWS, STACKS, TABLE, VALID
from p33 import WRITE
from pointers import moved_pointers
from sd_boot import PARAMETERS
from test_diff_clock import EARLY_CLOCK, VOLTAGE_INIT, ClockPort
from test_diff_reset import load_image, reset

MMU_ENABLE, TABLE_WRITE = 1, 1 << 4
PMU_CON1, WDT_CON = 0x31, 0x80
KEY = 0x101044
FLASH_END = 0x101070
WINDOWS = (*POOL_WINDOWS, (STACKS, size("Stacks")), *SCHEDULER_RAM)


def debug_bounds(machine):
    symbols = machine.symbols
    guard = symbols["stack_magic"]
    return {FLASH_END: symbols["__ram_load"], 0x101050: guard + 15, 0x101054: guard,
            0x101058: symbols["__ram_code_end"] - 1, 0x10105C: symbols["__ram_code_start"],
            0x10F0D8: machine.irq_stack_top, 0x10F0DC: symbols["__irq_stack_bottom"]}


def startup_io(factory, linked):
    """Check the debug unit against the bounds of each image, in write order."""
    original, bounds = debug_bounds(factory), debug_bounds(linked)
    require(original[FLASH_END] == DATA, "Factory flash limit")
    writes = {}
    for address, value in original.items():
        write = (address, 4, True, value)
        require(factory.regs[address] == value and write in factory.io,
                f"Factory debug bound {address:#x}")
        writes[write] = (address, 4, True, bounds[address])
    return [writes.get(event, event) for event in factory.io], {**factory.regs, **bounds}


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
        kernel = self.symbols["kernel_start"]
        reset(self, kernel)
        self.cpu.del_breakpoint(kernel)
        # reset() pre-fills the RAM around the IRQ stack with the guard value.
        # Start with different bytes so both fills must actually run.
        for guard in (at("stack_magic"), self.irq_stack_top):
            self.store(guard, b"\xa5"*16)
        for name, task in (("timer_task", b"systimer"), ("app_core", b"app_core")):
            target = self.symbols[name]
            self.cpu.add_breakpoint(target)
            require(self.resume(self.cpu.pc, 400000, (target,)) == target, f"Dispatch {name}")
            self.cpu.del_breakpoint(target)
            current, = self.read(RUNNING, "I")
            require(self.load(current + field("Task.name"), 12).split(b"\0")[0] == task,
                        f"Running {task}")
            require(self.cpu.get_reg("ssp") == self.irq_stack_top, "System stack after dispatch")
        require(self.regs[KEY] == 0, "Debug window left open")
        require(self.load(0, 64) == b"\xff"*64, "Null page guard")
        for guard in (at("stack_magic"), self.irq_stack_top):
            require(self.load(guard, 16) == b"\x5a"*16, "Interrupt stack guard")
        for line, name in ((1, "exception_irq_handler"), (3, "tick_irq"), (5, "timer_clock_irq"),
                           (60, "context_irq")):
            require(self.read(VECTORS+4*line, "I") == (self.symbols[name],), name)

    def p33_access(self, op, address, value):
        if op == WRITE and address == 0xA0 and value & 16:
            self.events.append("reset")
        else:
            super().p33_access(op, address, value)

    def idle_failure(self, allocator):
        """Fail one IDLE allocation after the application and timer tasks are ready."""
        self.loader()
        core = self.cpu
        kernel = self.symbols["kernel_start"]
        reset(self, kernel)
        core.del_breakpoint(kernel)
        scheduler = self.symbols["vTaskStartScheduler"]
        stops = scheduler, scheduler+0x2000000
        for pc in stops:
            core.add_breakpoint(pc)
        require(self.resume(kernel, 400000, stops) in stops, "Scheduler startup")
        for pc in stops:
            core.del_breakpoint(pc)
        require(self.read(SCHEDULER, "I") == (2,) and self.read(LOCK_DEPTH, "I") == (0,),
                "Expected timer and application tasks")
        original = tuple(self.load(*part) for part in SCHEDULER_DATA)
        stacks = self.load(STACKS, size("Stacks"))

        stack = allocator == "pvPortVMallocStack"

        def deny(length, *_):
            expected = 2 if stack else 3
            require(self.read(at("stacks", "used"), "B") == (expected,), "Idle stack reservation")
            self.events.append(length)
            return 0

        self.hook(allocator, deny)
        self.resume(core.pc, 100000, allow_idle=True)
        allocation = 256 * 4 if stack else size("Task")
        require(core.status == IDLE and self.events == [allocation], "Failed idle task startup")
        # Resume after IDLE once to check the back edge in kernel_start.
        wait = core.pc
        require(self.run(2) == 2 and core.status == IDLE and core.pc == wait,
                "Kernel must keep waiting")
        require(self.load(STACKS, size("Stacks")) == stacks and
                tuple(self.load(*part) for part in SCHEDULER_DATA) == original and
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
        # The wait loop is the ninth halfword of exception_irq_handler in every build.
        spin = handler+16
        core.add_breakpoint(spin)
        self.resume(handler, 8000, (spin,))
        require(core.pc == spin and self.run(1) == 1 and core.pc == spin, "Exception wait loop")
        require(self.events == ["reset"], "Processor reset")
        require(core.get_reg("sp") == self.irq_stack_top-24*4, "Exception frame")


def check_startup_ram(factory, rebuilt, *extra):
    for start, length in (*WINDOWS, *extra):
        original = factory.load(start, length)
        linked = rebuilt.load(start, length)
        require(moved_pointers(start, original, linked, rebuilt.image.moved) == linked,
                f"Startup RAM {start:#x}")


def boot_order(cpu):
    """Observe the live boundaries between memory, clocks and interrupt setup."""
    calls = []
    # Count only input arguments. Unused registers can differ between images.
    arguments = {"p33_and_1byte": 2, "p33_tx_1byte": 2, "p33_or_1byte": 2,
                 "clk_voltage_init": 0, "clk_early_init": 0, "clock_dump": 0, "request_irq": 2,
                 "sys_timer_init": 0, "tick_timer_init": 0}

    def observe(name, *args):
        if name.startswith("p33_") and args[0] != WDT_CON:
            return
        if name == "p33_tx_1byte" and not args[1]:
            require(cpu.read(at("memory_init.init"), "B") == (1,) and
                    cpu.regs[MMU] & (MMU_ENABLE | TABLE_WRITE) == MMU_ENABLE,
                    "MMU ready before watchdog")
            for guard in (at("stack_magic"), cpu.irq_stack_top):
                require(cpu.load(guard, 16) == b"\x5a"*16, "Stack guard before watchdog")
        # The factory folds the clock arguments into the two routines.
        if name == "clk_voltage_init" and not cpu.factory:
            require(args[:3] == VOLTAGE_INIT, "BR23 core voltage settings")
        if name == "clk_early_init" and not cpu.factory:
            require(args[:3] == EARLY_CLOCK, "BR23 oscillator and system clock settings")
        if name == "request_irq" and not cpu.factory:
            require(args[3] == 0, "Route startup interrupts to CPU 0")
        if name == "sys_timer_init":
            require(cpu.read(VECTORS+4, "I") == (cpu.symbols["exception_irq_handler"],) and
                    cpu.load(0, 64) == b"\xff"*64, "Exception and null guards before timers")
        calls.append((name, args[:arguments[name]], cpu.p33.regs[PMU_CON1]))

    for name in arguments:
        cpu.observe_call(name, partial(observe, name))
    # The factory inlines setup_arch into kernel_start.
    entry_state = []
    if not cpu.factory:
        cpu.observe_call("setup_arch",
                         lambda *_: entry_state.append(cpu.read(at("memory_init.init"), "B")[0]))
    cpu.boot()
    if not cpu.factory:
        require(entry_state == [0], "Enter setup_arch once before memory initialization")
    return calls


def test_startup(elf, app):
    visited = set()
    for status in (0, 0x35, 0x80, 0xB5):
        factory, rebuilt = Startup(app=app), Startup(elf=elf)
        load_image(rebuilt, elf)
        for cpu in (factory, rebuilt):
            cpu.p33.regs[PMU_CON1] = status
        require(boot_order(factory) == boot_order(rebuilt), "Watchdog, clock and IRQ sequence")
        for cpu in (factory, rebuilt):
            cpu.exception()
        check_startup_ram(factory, rebuilt, (at("crc_lock"), size("Queue")))
        require(startup_io(factory, rebuilt) == (rebuilt.io, rebuilt.regs), "Startup registers")
        visited.update(factory.coverage())
    for allocator in ("pvPortVMallocStack", "pvPortMalloc"):
        factory, rebuilt = Startup(app=app), Startup(elf=elf)
        load_image(rebuilt, elf)
        for cpu in (factory, rebuilt):
            cpu.idle_failure(allocator)
        require(startup_io(factory, rebuilt) == (rebuilt.io, rebuilt.regs), "Fallback registers")
        check_startup_ram(factory, rebuilt)
        visited.update(factory.coverage())
    return Counter(kernel_start=6, exception_irq_handler=4), visited
