"""Execute the application startup sequence on the stack created by the kernel."""

from collections import Counter

from app_stages import ADC_SETUP, FRAME, stage
from diff_boot import BOOT, BTIF, SECONDARY, BootPort
from diff_kernel import KernelPair
from diff_reset import load_image
from diff_startup import Startup
from events import DISPATCHER
from kernel import READY, RUNNING, SCHEDULER, members
from machine import VECTORS, require
from memory import BASE, PAGE, STACKS, TABLE, VALID, WINDOW
from nor import PARTITION
from sleep import POWER
from vfs import MOUNTS, bind_mounts

DEBUG, PSRAM = 0x100100, 0x1F0500


class BoardStartup(Startup, BootPort):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys((DEBUG, PSRAM, 0x1E3E04, 0x1E5020, 0x1E5060, 0x1E50A0, 0x1E50E0), 0))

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
        for line, name, irq in ((34, "sleep_clients_irq", 0x1E0D938),
                                (35, "sleep_system_irq", 0x1E0D992)):
            require(self.read(VECTORS+4*line, "I") == (self.symbols.get(name, irq),), name)
        require(self.read(BOOT+4, "III") == (PARTITION, 0, 8192), "VM mounted")
        require(self.read(0x6D98, "I") == (BTIF,), "Address partition")
        require(self.read(DISPATCHER, "B") == (1,), "Event task")
        task, = self.read(RUNNING, "I")
        require(self.load(task+8, 8) == b"app_core", "Return to core task")


def check_tasks(pair):
    factory, rebuilt = pair.both
    # The compiler changes frame sizes and saved PCs. When a task blocks,
    # the kernel lends its unused stack pages to the next task. The backing
    # pages can therefore change order inside the core stack reservation.
    tasks = [task for i in range(13) for task in members(factory, READY+20*i)]
    names = {factory.load(task+8, 12).split(b"\0")[0] for task in tasks}
    require(len(tasks) == 4 and names == {b"app_core", b"systimer", b"IDLE", b"sys_event"}, "Tasks")
    for task in tasks:
        for cpu in (factory, rebuilt):
            sp, words = cpu.read(task, "II")
            base, = cpu.read(task+64, "I")
            require(base <= sp < base+words*4 and sp % 4 == 0, "Saved stack pointer")
            cpu.physical(sp)
    core, = factory.read(RUNNING, "I")
    first = (factory.read(core+64, "I")[0]-BASE)//PAGE
    last = first+factory.read(core+4, "I")[0]*4//PAGE
    left, right = factory.read(TABLE, "1536H"), rebuilt.read(TABLE, "1536H")
    require(sorted(left[first:last]) == sorted(right[first:last]), "Backing pages of app_core")
    heap = []
    for index, (a, b) in enumerate(zip(left, right, strict=True)):
        if first <= index < last:
            require((a & VALID) == (b & VALID), "Virtual stack mapping")
        else:
            require(a == b, "Page table outside app_core")
        if a & VALID and index >= 480:
            # Compare every allocated heap word except the four saved SPs.
            start = BASE + index * PAGE
            end = start + PAGE
            for task in sorted(t for t in tasks if start <= t < end):
                if task > start:
                    heap.append((start, task - start))
                start = task + 4
            if start < end:
                heap.append((start, end - start))
    pair.windows += tuple(heap)


def compare(elf, app):
    windows = ((WINDOW, 232), (STACKS, 204), (READY, 268), (BOOT, 40), (SCHEDULER, 52),
               (POWER, 352), (0x6D98, 84), (DISPATCHER, 36), (MOUNTS, 8))
    coverage = set()
    for route in range(5):
        pair = KernelPair(elf, app, windows, BoardStartup)
        factory, rebuilt = pair.both
        load_image(rebuilt, elf)
        for cpu in (factory, rebuilt):
            cpu.regs.update({DEBUG: int(route < 4), PSRAM: route & 1, SECONDARY: (route & 3) << 21})
            cpu.setup_board()
        check_tasks(pair)
        require(len(bind_mounts(pair)) == 1, "Board SDFILE mount")
        pair.check("board startup")
        require(factory.io == rebuilt.io and factory.regs == rebuilt.regs, "Board registers")
        require(factory.cycles == rebuilt.cycles, "Board SPI")
        coverage.update(factory.coverage())
    return Counter(board_init=5), coverage
