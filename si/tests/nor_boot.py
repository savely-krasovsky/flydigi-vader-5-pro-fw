"""Cold boot and restart with SDFILE and the running image on one simulated NOR."""

from addresses import at
from board import controller
from boot_contract import (APP_OFFSET, CONFIG_SIZE, PROTECTED_END, SDFILE_ROOT as ROOT,
                           check_board, prepare_loader)
from files import entry
from first_boot import seed_peers
from flash import SFC
from flash_port import ACTIVE
from kernel import DEADLINE, LOCK_DEPTH, TICKS
from machine import FLASH, VECTORS, require
from nor import LIMIT, STATE, WINDOW
from pointers import ALIAS
from sleep import CLIENT, SYSTEM
from test_diff_adc import ADC, LAST, READY, RESULT
from test_diff_boot import BOOT, PARAMETERS
from test_diff_dongle import boot_model, compare_state
from test_diff_user_config import BT
from test_diff_vfs import IMAGE, header
from timers import HIGH_TICKS, LINE as TIMER1_IRQ
from vm import CURRENT

# The first SDFILE application directory maps flash offset 0x3000 at
# 0x1e00000. Its six entries end at the BR23 reset vector. Only synthetic
# configuration data follow the flat program. No loader is executed.
SECTOR = 4096
ADDRESS_BOOK, CONFIG_REGIONS = at("addresses"), at("config_regions")
VM_OFFSET, BTIF_OFFSET = 0x7C000, 0x7E000
VM = ROOT + VM_OFFSET - APP_OFFSET
BTIF = ROOT + BTIF_OFFSET - APP_OFFSET
CAPACITY = ROOT + LIMIT - APP_OFFSET
NAME = b"Simulated board"


def defaults():
    # One active entry in the indexed name table, a blank address and
    # distinctive microphone and DAC gains in the AEC record.
    names = b"\x01" + NAME.ljust(32, b"\0") + bytes(19*33)
    return (bytes(4) + entry(101, names) + entry(102, b"\xff"*6) +
            entry(604, bytes((5, 17)) + bytes(34)))


class VolumeBoot(boot_model()):
    physical_base = APP_OFFSET
    mapped_base = ROOT

    def __init__(self, *, app, **options):
        self.config = FLASH + len(app)
        self.resources = self.config + CONFIG_SIZE
        require(self.resources-ROOT+APP_OFFSET <= PROTECTED_END,
                "Program and defaults must fit within PRCT")
        super().__init__(app=app, **options)

    def map_nor(self):
        # Machine already maps the application code and RAM load image.
        for start, stop in ((ROOT, FLASH), (self.config, CAPACITY)):
            self.cpu.map(start, stop-start, writable=False)
            self.store(start, b"\xff"*(stop-start))

    def install_volume(self):
        config = defaults()
        require(len(config) <= CONFIG_SIZE, "Oversized configuration")
        self.seed_cache(VM >> 12)
        self.write(PARAMETERS, "IIIHH8s", ROOT, APP_OFFSET, ROOT, 0x1234, 0x3210, bytes(range(8)))
        directory = b"".join((
            header(b"app_area_head", FLASH, self.resources-ROOT, 0x83, True, alignment=0xFF),
            header(b"app.bin", FLASH-ROOT, self.config-FLASH, 0x82, alignment=0xFF),
            header(b"cfg_tool.bin", self.config-ROOT, CONFIG_SIZE, 0x82, alignment=0xFF),
            header(b"VM", VM_OFFSET, 2*SECTOR, 0x12, alignment=0x81),
            header(b"PRCT", 0, PROTECTED_END, 0x92, alignment=0x82),
            header(b"BTIF", BTIF_OFFSET, SECTOR, 0x92, True, alignment=0x81),
        ))
        require(ROOT + len(directory) == FLASH, "SDFILE application directory")
        self.store(ROOT, directory)
        self.store(self.config, config)
        self.nor_commands = []
        self.nor_pending = False
        self.delivered = []

    def defer_irq(self, line):
        core = self.cpu
        require(not self.regs[SFC] & 1 and not core.get_reg("icfg") & 0x200 and
                self.read(LOCK_DEPTH, "I") == (1,), "NOR critical section")
        entries = core.get_reg("irq_entries")
        handler, = self.read(VECTORS + 4*line, "I")

        def accept(*_):
            core.irq_line(line, 0)
            require(not self.nor_pending and self.regs[SFC] & 1 and
                    self.read(ACTIVE, "B") == (0,), "Flash fetch before port release")
            # The interrupt comes right after the STI of interrupt_unlock.
            resume = core.get_reg("reti") - ALIAS
            unlock = self.symbols["interrupt_unlock"]
            require(core.get_reg("irq_entries") == entries+1 and
                    self.read(LOCK_DEPTH, "I") == (0,) and
                    unlock < resume < unlock + 32 and core.decode(resume - 2) == ("sti", 2),
                    "Deferred NOR IRQ")
            self.delivered.append(line)

        self.observe_call(handler, accept)
        core.irq_line(line, 1)

    def apply(self):
        opcode, *data = (byte for _, _, byte in self.selected_bytes)
        if self.nor_pending:
            require(opcode == 5, "Command before NOR ready")
            if not data[-1] & 1:
                self.nor_pending = False
                self.responses = None
        elif opcode in (2, 0x20):
            offset = int.from_bytes(data[:3], "big")
            size = len(data)-3 if opcode == 2 else SECTOR
            require((VM_OFFSET <= offset < offset+size <= VM_OFFSET+2*SECTOR) or
                    (BTIF_OFFSET <= offset < offset+size <= BTIF_OFFSET+SECTOR),
                    "Write outside record sectors")
            self.nor_commands.append((offset, size))
            self.nor_pending = True
            self.responses = iter((1, 0) if opcode == 2 else (1, 1, 0))
            # Latch an interrupt at CS release, before the first busy poll.
            if offset == VM_OFFSET and opcode == 0x20:
                self.defer_irq(TIMER1_IRQ)
            elif offset == BTIF_OFFSET:
                require(next(self.samples, None) is None and self.regs[ADC] & 16, "ADC after trim")
                self.samples = None
                self.regs[RESULT] = 482
                self.regs[ADC] |= 128
                self.defer_irq(READY)
        else:
            require(opcode in (0x9F, 6), f"Unexpected NOR command {opcode:#x}")
        super().apply()

    def watch_idle(self):
        intervals = []

        def request(*_):
            deadline, = self.read(DEADLINE, "I")
            now, = self.read(TICKS, "I")
            intervals.append(deadline - now)
            require(self.read(at("power", "flags"), "B") == (0,) and
                    self.read(CLIENT, "I") == (0,) and
                    self.read(SYSTEM, "2I") == (self.at(SYSTEM),)*2, "Boot sleep policy")

        def standby(*_):
            raise AssertionError("Unexpected PMU standby during boot")

        self.observe_call("power_sleep", request)
        self.observe_call("standby_enter", standby)
        return intervals

    def protected_bytes(self):
        # The loader prefix lies below the mapped window. The
        # command check also excludes writes to those physical offsets.
        return (self.load(ROOT, FLASH-ROOT), self.load(FLASH, self.config-FLASH),
                self.load(self.config, VM-self.config),
                self.load(BTIF+SECTOR, CAPACITY-BTIF-SECTOR))

    def check_mount(self):
        size = self.resources - ROOT
        partition = (0xFF, VM_OFFSET, 0, 2*SECTOR, APP_OFFSET, ROOT)
        # The firmware leaves the reserved word after the offset unwritten.
        store, offset, _, *extent = self.read(BOOT, "B3x6I")
        require((store, offset, 0, *extent) == (*partition, size), "NOR handoff")
        *limits, store, offset, _, end, load, root = self.read(STATE, "3IB3x5I")
        require((*limits, store, offset, 0, end, load, root) ==
                (size, LIMIT, self.jedec, *partition), "Flash map")
        require(self.regs[WINDOW] == 2 and self.regs[WINDOW+8] == 0x1FFFFFF and
                self.regs[WINDOW+12] == VM, "Flash window")
        require(self.read(IMAGE, "4I") == (APP_OFFSET, ROOT, ROOT, self.resources), "SDFILE roots")
        require(self.read(ADDRESS_BOOK, "I") == (BTIF,), "Absolute address sector")
        require(self.read(CONFIG_REGIONS, "B3xIIB3xII") ==
                (1, self.config+4, CONFIG_SIZE-4, 0, BTIF+512, 0), "Defaults and override regions")
        require(self.load(BT, len(NAME)+1) == NAME+b"\0" and
                self.read(controller("settings.dac_gain"), "BB") == (17, 5),
                "Indexed name and gain defaults")

    def launch_volume(self, retained):
        prepare_loader(self)
        intervals = self.watch_idle()
        if retained is not None:
            self.store(VM, retained)
        protected = self.protected_bytes()
        self.observe_call("records_read", lambda *args: seed_peers(self, *args[:3]))
        self.dispatch(retained is not None, VM+4, oscillator_saved=False)
        self.traffic = self.start_host(None, None)
        check_board(self)
        self.check_mount()
        require(intervals == [2, 2], "Idle requests before first input")
        require(not self.nor_pending and not self.write_enabled, "NOR not ready")
        expected = [(VM_OFFSET, SECTOR), (VM_OFFSET+SECTOR, SECTOR), (VM_OFFSET, 4),
                    (BTIF_OFFSET, 10), (VM_OFFSET+4, 4), (VM_OFFSET+8, 20)]
        require(self.nor_commands == (expected if retained is None else []), "NOR changes")
        require(self.delivered == ([TIMER1_IRQ, READY] if retained is None else []),
                "NOR IRQ order")
        if retained is None:
            require(self.read(HIGH_TICKS, "I") == (11,) and self.read(LAST, "H") == (482,) and
                    not self.regs[ADC], "Timer and ADC results after flash operations")
        polls = [event[1][1:] for event in self.events
                 if event[0] == "SPI0" and event[1][0] == (1, False, 5)]
        expected_status = [1, 1, 0]*2 + [1, 0]*4 if retained is None else []
        require(polls == [[(1, True, status)] for status in expected_status], "NOR busy polling")
        require(self.protected_bytes() == protected, "Write outside storage")
        require(self.read(VM, "I") == (CURRENT,), "Formatted VM bank")
        require(self.load(BTIF, 10) == entry(102, self.load(controller("local_address"), 6)),
                "Saved address")
        records = self.load(VM, BTIF+SECTOR-VM)
        require(retained is None or records == retained, "Restart changed storage")
        return records


def compare_volume(app, image, names, pointers):
    # The defaults follow the program. Keep them at one address.
    image = image.ljust(len(app), b"\xff")
    saved = (None, None)
    for _ in range(2):
        pair = VolumeBoot(app=app), VolumeBoot(app=image, names=names)
        result = tuple(cpu.launch_volume(data) for cpu, data in zip(pair, saved, strict=True))
        compare_state(*pair, pointers)
        require(result[0] == result[1], "NOR contents")
        require(pair[0].traffic == pair[1].traffic, "HCI exchange on NOR startup")
        saved = result
