"""Execute the application startup sequence on the stack created by the kernel."""

from collections import Counter

from addresses import at, field, size
from app_stages import ADC_SETUP, FRAME, stage
from events import DISPATCHER
from files import entry
from kernel import READY, RUNNING, SCHEDULER, members
from machine import IDLE, VECTORS, require
from memory import BASE, PAGE, POOL_WINDOWS, STACKS, TABLE, VALID
from nor import PARTITION, VM_DATA
from sleep import POWER
from test_diff_boot import BOOT, BTIF, MAPPED, SECONDARY, BootPort
from test_diff_kernel import KernelPair
from test_diff_reset import load_image
from test_diff_startup import Startup
from vfs import MOUNTS, bind_mounts
from vm import CURRENT
from wakeup import ACTIVE_WAKE, PIN_TABLE, check_board_wake

DEBUG, PSRAM = 0x100100, 0x1F0500


class BoardStartup(Startup, BootPort):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys((DEBUG, PSRAM, 0x1E3E04, 0x1E5020, 0x1E5060,
                                        0x1E50A0, 0x1E50E0), 0))

    def loader(self):
        # BootPort already supplied a flash image descriptor.
        pass

    def setup_board(self):
        self.boot()
        self.call_stack = self.cpu.get_reg("sp")
        end = stage(self, ADC_SETUP)
        self.cpu.add_breakpoint(end)
        require(self.resume(self.cpu.pc, 900000, (end,)) == end, "Board setup")
        require(self.cpu.get_reg("sp") == self.call_stack - FRAME, "Core board frame")
        for line, name in ((34, "sleep_clients_irq"), (35, "sleep_system_irq")):
            require(self.read(VECTORS+4*line, "I") == (self.symbols[name],), name)
        require(self.read(at("boot_info", "vm.start"), "III") == (PARTITION, 0, 8192), "VM mounted")
        require(self.read(at("addresses"), "I") == (BTIF,), "Address partition")
        require(self.read(DISPATCHER, "B") == (1,), "Event task")
        task, = self.read(RUNNING, "I")
        require(self.load(task + field("Task.name"), 8) == b"app_core", "Return to core task")


class ErasedBoard(BoardStartup):
    def __init__(self, **options):
        super().__init__(**options)
        self.store(VM_DATA, b"\xff" * 8192)


def without_volume(elf, app):
    # An absent directory entry requests a reset before VM formatting
    # and pin setup. Leave power on to observe the scheduler after it.
    pair = KernelPair(elf, app, ((ACTIVE_WAKE, 4), (PIN_TABLE, 32), (MOUNTS, 8)), BoardStartup)
    load_image(pair.rebuilt, elf)
    for cpu in pair.both:
        cpu.store(MAPPED + 64, cpu.load(MAPPED + 96, 32))
        cpu.boot()
        cpu.resume(cpu.cpu.pc, 900000, allow_idle=True)
        require(cpu.events == ["reset"] and cpu.cpu.status == IDLE, "Missing VM reset")
        require(not cpu.cycles and cpu.read(ACTIVE_WAKE, "I") == (0,), "Reset before board setup")
    pair.check("missing VM")
    require(pair.factory.p33.accesses == pair.rebuilt.p33.accesses, "Missing VM P33 sequence")
    return pair.factory.coverage()


def check_tasks(pair):
    factory, rebuilt = pair.both
    tasks = [task for i in range(13) for task in members(factory, READY + size("TaskList")*i)]
    names = {factory.load(task + field("Task.name"), 12).split(b"\0")[0] for task in tasks}
    require(len(tasks) == 4 and names == {b"app_core", b"systimer", b"IDLE", b"sys_event"}, "Tasks")
    for task in tasks:
        for cpu in (factory, rebuilt):
            sp, words = cpu.read(task, "II")
            base, = cpu.read(task + field("Task.stack"), "I")
            require(base <= sp < base+words*4 and sp % 4 == 0, "Saved stack pointer")
            cpu.physical(sp)
    # Compare the page tags in place and every allocated heap page,
    # including the four saved stack pointers. The initial 480 virtual
    # pages hold the stacks themselves, which contain linked return PCs.
    tags = factory.read(TABLE, "1536H")
    pair.windows += tuple((BASE + i * PAGE, PAGE) for i in range(480, len(tags)) if tags[i] & VALID)


def test_board_start(elf, app):
    windows = (*POOL_WINDOWS, (STACKS, size("Stacks")), (READY, 268), (BOOT, size("BootInfo")),
               (SCHEDULER, 52), (POWER, field("PowerState.enter")),
               (at("addresses"), size("addresses")), (DISPATCHER, size("EventDispatcher")),
               (MOUNTS, 8))
    coverage = without_volume(elf, app)
    cases = [(route, "default") for route in range(5)] + [(0, "erased"), (0, "alternate")]
    for route, settings in cases:
        model = ErasedBoard if settings == "erased" else BoardStartup
        pair = KernelPair(elf, app, windows, model)
        factory, rebuilt = pair.both
        load_image(rebuilt, elf)
        for cpu in (factory, rebuilt):
            cpu.regs.update({DEBUG: int(route < 4), PSRAM: route & 1, SECONDARY: (route & 3) << 21})
            if settings == "alternate":
                record = bytes((0x55, 0, 0, 0, 0, 0xC6)) + bytes(18)
                cpu.store(VM_DATA + 4, entry(123, record))
            cpu.setup_board()
            require("reset" not in cpu.events, "Unexpected board reset")
            check_board_wake(cpu, settings == "alternate")
            if settings == "erased":
                expected = CURRENT.to_bytes(4, "little") + b"\xff" * (8192 - 4)
                require(cpu.load(VM_DATA, 8192) == expected, "Format an empty VM partition")
        check_tasks(pair)
        require(len(bind_mounts(pair)) == 1, "Board SDFILE mount")
        pair.check("board startup")
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs, "Board registers")
        require(factory.cycles == rebuilt.cycles, "Board SPI")
        coverage.update(factory.coverage())
    return Counter(board_init=len(cases), missing_vm=1), coverage
