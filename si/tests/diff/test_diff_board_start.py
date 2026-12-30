"""Execute the application startup sequence on the stack created by the kernel."""

from collections import Counter
from struct import unpack_from

from addresses import at, field, size
from app_stages import ADC_SETUP, check_frame, stage
from baseband import register_value, registers
from board import controller
from events import DISPATCHER
from files import entry
from kernel import READY, RUNNING, SCHEDULER, TASK_LISTS, members
from machine import IDLE, VECTORS, require
from memory import BASE, MMU_WINDOWS, PAGE, STACKS, TABLE, VALID
from nor import MAPPED, PARTITION, VM_DATA
from pointers import LinkedAddress
from sd_boot import BOOT, BTIF, SECONDARY
from sleep import POWER
from storage import CRC
from test_diff_boot import BootPort
from test_diff_kernel import KernelPair
from test_diff_reset import load_image
from test_diff_startup import Startup, startup_io
from vfs import MOUNTS, bind_mounts
from vm import CURRENT
from wakeup import ACTIVE_WAKE, PIN_TABLE, bind_wake_profiles, check_board_wake

DEBUG, PSRAM = 0x100100, 0x1F0500


def listener_input(machine, events):
    """Name the list head, callback and task in the CRC input of each listener."""
    symbols = ("app_core_event_handler", "usb_device_dispatch", "core_name", "user_name")
    names = {machine.symbols[name]: name for name in symbols}
    head = machine.at(at("events", "handlers"))
    callback, length = field("Listener.callback"), size("Listener")
    result = list(events)
    for start, event in enumerate(events):
        if event[0] != CRC:
            if len(event) == 4 and event[1:3] == (4, True):
                result[start] = (*event[:3], register_value(machine, event[0], event[3]))
            continue
        record = events[start:start + length]
        if len(record) != length or any(e[:3] != (CRC, 4, True) for e in record):
            continue
        data = bytes(event[3] for event in record)
        words = unpack_from("<2I", data, callback)
        if all(word in names for word in words):
            for offset in (0, 4):
                if unpack_from("<I", data, offset) == (head,):
                    result[start+offset:start+offset+4] = [("handlers", i) for i in range(4)]
            result[start + callback:start + callback + 8] = [
                (names[word], byte) for word in words for byte in range(4)]
    return result


def compare_io(factory, rebuilt, message):
    """Compare the registers and every access to them since reset."""
    io, regs = startup_io(factory, rebuilt)
    require(listener_input(factory, io) == listener_input(rebuilt, rebuilt.io), message)
    # The last checksum can belong to a listener, whose record has the
    # addresses of its callback and task. The input above is the same.
    result = CRC + 4
    require({**regs, result: 0} == {**registers(rebuilt), result: 0}, message)
    require(factory.cycles == rebuilt.cycles, message)


class BoardStartup(Startup, BootPort):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys((DEBUG, PSRAM, 0x1E3E04, 0x1E5020, 0x1E5060,
                                        0x1E50A0, 0x1E50E0), 0))

    def loader(self):
        # BootPort already supplied a flash image descriptor.
        pass

    def setup_board(self):
        # SI leaves both oscillator loads clear until the early board callback.
        caps = at("rf") + 2
        startup = []
        self.observe_call("clk_voltage_init",
                          lambda *_: startup.append(("voltage", self.read(caps, "BB"))))
        self.observe_call("app_version_check", lambda *_: startup.append("version"))
        self.observe_call("sdfile_version", lambda flag, *_: startup.append(("sdfile", flag)))
        self.observe_call("app_chip_set_osc_cap",
                          lambda *_: startup.append(("radio", self.read(caps, "BB"))))
        self.boot()
        self.call_stack = self.cpu.get_reg("sp")
        end = stage(self, ADC_SETUP)
        self.cpu.add_breakpoint(end)
        require(self.resume(self.cpu.pc, 900000, (end,)) == end, "Board setup")
        require(startup == [("voltage", (0, 0)), "version", ("sdfile", 1), ("radio", (0, 0))],
                "Check SDFILE after clock setup and before oscillator trim")
        require(self.read(caps, "BB") == (4, 4), "Board oscillator loads before ADC setup")
        check_frame(self, self.call_stack, "Core board frame")
        for line, name in ((34, "sleep_clients_irq"), (35, "sleep_system_irq")):
            require(self.read(VECTORS+4*line, "I") == (self.symbols[name],), name)
        start, _, length = self.read(at("boot_info", "vm.start"), "III")
        require((start, length) == (PARTITION, 8192), "VM mounted")
        require(self.read(at("btif_cfg"), "I") == (BTIF,), "Address partition")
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
    bind_wake_profiles(pair)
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
    tasks = [task for queue in TASK_LISTS for task in members(factory, queue)]
    names = {factory.load(task + field("Task.name"), 12).split(b"\0")[0] for task in tasks}
    require(len(tasks) == 4 and names == {b"app_core", b"systimer", b"IDLE", b"sys_event"}, "Tasks")
    for task in tasks:
        for cpu in (factory, rebuilt):
            sp, words = cpu.read(task, "II")
            base, = cpu.read(task + field("Task.stack"), "I")
            require(base <= sp < base+words*4 and sp % 4 == 0, "Saved stack pointer")
            cpu.physical(sp)
        pair.bind_pointer(task, LinkedAddress(*(cpu.read(task, "I")[0] for cpu in pair.both)))
    # The initial 480 virtual pages hold the stacks. How deep the board
    # setup reaches there depends on its frames, and that decides the order
    # of the physical pages. Compare the heap by its virtual addresses.
    tags = (enumerate(cpu.read(TABLE, "1536H")) for cpu in pair.both)
    heap, linked = ([i for i, tag in pages if i >= 480 and tag & VALID] for pages in tags)
    require(heap == linked, "Heap pages")
    pair.windows += tuple((BASE + i * PAGE, PAGE) for i in heap)


def test_board_start(elf, app):
    windows = (*MMU_WINDOWS, (STACKS, size("Stacks")), (READY, 268), (BOOT, size("BootInfo")),
               (SCHEDULER, 52), (POWER, field("PowerState.enter")),
               (at("btif_cfg"), size("btif_cfg")), (DISPATCHER, size("EventDispatcher")),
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
                record = bytes((0x55, 2, 7, 30, 0, 0xC6)) + bytes(18)
                cpu.store(VM_DATA + 4, entry(123, record))
            cpu.setup_board()
            require("reset" not in cpu.events, "Unexpected board reset")
            check_board_wake(cpu, settings == "alternate")
            # The board keeps the slot and wake profile but overrides the
            # stored startup option and rumble level before ADC setup.
            slot = 7 if settings == "alternate" else 0
            require(cpu.read(at("runtime", "startup_slot"), "B") == (slot,), "Startup slot")
            require(cpu.read(controller("startup_option"), "B") == (4,) and
                    cpu.read(controller("rumble.profile"), "B") == (184,), "Board overrides")
            if settings == "erased":
                expected = CURRENT.to_bytes(4, "little") + b"\xff" * (8192 - 4)
                require(cpu.load(VM_DATA, 8192) == expected, "Format an empty VM partition")
        check_tasks(pair)
        mounts = bind_mounts(pair)
        require(len(mounts) == 1, "Board SDFILE mount")
        pair.bind_pointer(mounts[0] + field("Mount.path"), "sd_root")
        pair.check("board startup")
        compare_io(factory, rebuilt, "Board registers and SPI")
        coverage.update(factory.coverage())
    return Counter(board_init=len(cases), missing_vm=1), coverage
