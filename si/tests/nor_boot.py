"""Cold boot and restart with SDFILE and the running image on one simulated NOR."""

from board import CONTROLLER
from boot_contract import check_board, prepare_loader
from diff_adc import ADC, LAST, READY, RESULT
from diff_boot import BOOT, PARAMETERS
from diff_dongle import boot_model, compare_state
from diff_user_config import BT, SETTINGS
from diff_vfs import header
from files import entry
from flash import SFC
from flash_port import ACTIVE
from kernel import DEADLINE, LOCK_DEPTH, TICKS
from machine import DATA, DATA_SIZE, FLASH, VECTORS, require
from nor import BASE, LIMIT
from sleep import CLIENT, POWER, SYSTEM
from timers import HIGH_TICKS, LINE as TIMER1_IRQ

# Synthetic directory and sector locations. Only the application load
# addresses are fixed by the BR23 executable.
ROOT = 0x1E00000
END = DATA + DATA_SIZE
SECTOR = 4096
BTIF = (END+SECTOR-1) & -SECTOR
VM = BTIF+SECTOR
VM_OFFSET = BASE+VM-ROOT
CAPACITY = ROOT+LIMIT-BASE
NAME = b"Simulated board"


def defaults():
    # One active entry in the indexed name table, a blank address and
    # distinctive microphone and DAC gains in the AEC record.
    names = b"\x01" + NAME.ljust(32, b"\0") + bytes(19*33)
    return (bytes(4) + entry(101, names) + entry(102, b"\xff"*6) +
            entry(604, bytes((5, 17)) + bytes(34)))


class VolumeBoot(boot_model()):
    mapped_base = ROOT

    def map_nor(self):
        # Machine has already mapped [FLASH, END) read-only.
        for start, stop in ((ROOT, FLASH), (END, CAPACITY)):
            self.cpu.map(start, stop-start, writable=False)
            self.store(start, b"\xff"*(stop-start))

    def install_volume(self):
        config = defaults()
        require(END+len(config) <= BTIF, "Configuration overlaps address sector")
        self.seed_cache(VM >> 12)
        self.write(PARAMETERS, "IIIHH8s", ROOT, BASE, ROOT, 0x1234, 0x3210, bytes(range(8)))
        self.store(ROOT, header(b"root", 0, VM+2*SECTOR-ROOT, 3))
        self.store(ROOT+32, header(b"app.bin", FLASH-ROOT, END-FLASH))
        self.store(ROOT+64, header(b"btif", BTIF-ROOT, SECTOR))
        self.store(ROOT+96, header(b"vm", VM_OFFSET, 2*SECTOR, 16))
        self.store(ROOT+128, header(b"cfg_tool.bin", END-ROOT, len(config), 0, True))
        self.store(END, config)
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
            # The next PC following STI is the RAM alias of the final RTS.
            unlock = self.symbols.get("interrupt_unlock", 0xD70)
            require(core.get_reg("irq_entries") == entries+1 and
                    self.read(LOCK_DEPTH, "I") == (0,) and
                    core.get_reg("reti") == 0x2000000 + unlock + 18, "Deferred NOR IRQ")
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
            address = ROOT + int.from_bytes(data[:3], "big") - BASE
            size = len(data)-3 if opcode == 2 else SECTOR
            require(BTIF <= address < address+size <= VM+2*SECTOR, "Write outside record sectors")
            self.nor_commands.append((address, size))
            self.nor_pending = True
            self.responses = iter((1, 0) if opcode == 2 else (1, 1, 0))
            # Latch an interrupt at CS release, before the first busy poll.
            if address == VM and opcode == 0x20:
                self.defer_irq(TIMER1_IRQ)
            elif address == BTIF:
                require(next(self.samples, None) is None and self.regs[ADC] & 16, "ADC after trim")
                self.samples = None
                self.regs[RESULT] = 482
                self.regs[ADC] |= 128
                self.defer_irq(READY)
        super().apply()

    def watch_idle(self):
        intervals = []

        def request(*_):
            deadline, = self.read(DEADLINE, "I")
            now, = self.read(TICKS, "I")
            intervals.append(deadline - now)
            require(self.read(POWER+48, "B") == (0,) and self.read(CLIENT, "I") == (0,) and
                    self.read(SYSTEM, "2I") == (SYSTEM, SYSTEM), "Boot sleep policy")

        def standby(*_):
            raise AssertionError("Unexpected PMU standby during boot")

        self.observe_call(self.symbols.get("power_sleep", 0x1E2E720), request)
        self.observe_call(self.symbols.get("standby_enter", 0xBEA), standby)
        return intervals

    def launch_volume(self, retained):
        prepare_loader(self)
        intervals = self.watch_idle()
        if retained is not None:
            self.store(BTIF, retained)
        directory = self.load(ROOT, FLASH-ROOT)
        image = self.load(FLASH, END-FLASH)
        config = self.load(END, BTIF-END)
        self.dispatch(retained is not None, VM+4, oscillator_saved=False)
        self.start_host(None, None)
        check_board(self)
        require(intervals == [2, 2], "Idle requests before first input")
        require(self.read(BOOT+4, "5I") == (VM_OFFSET, 0, 2*SECTOR, BASE, ROOT), "NOR handoff")
        require(self.load(BT, len(NAME)+1) == NAME+b"\0" and self.read(SETTINGS+4, "BB") == (17, 5),
                "Indexed name and gain defaults")
        require(not self.nor_pending and not self.write_enabled, "NOR not ready")
        expected = [(VM, SECTOR), (VM+SECTOR, SECTOR), (VM, 4), (BTIF, 10), (VM+4, 4), (VM+8, 20)]
        require(self.nor_commands == (expected if retained is None else []), "NOR changes")
        require(self.delivered == ([TIMER1_IRQ, READY] if retained is None else []), "NOR IRQ order")
        if retained is None:
            require(self.read(HIGH_TICKS, "I") == (11,) and self.read(LAST, "H") == (482,) and
                    not self.regs[ADC], "Timer and ADC results after flash operations")
        polls = [event[1][1:] for event in self.events
                 if event[0] == "SPI0" and event[1][0] == (1, False, 5)]
        expected_status = [1, 1, 0]*2 + [1, 0]*4 if retained is None else []
        require(polls == [[(1, True, status)] for status in expected_status], "NOR busy polling")
        require(self.load(ROOT, FLASH-ROOT) == directory and self.load(FLASH, END-FLASH) == image and
                self.load(END, BTIF-END) == config, "Directory, application or defaults changed")
        require(self.load(BTIF, 10) == entry(102, self.load(CONTROLLER+644, 6)), "Saved address")
        return self.load(BTIF, CAPACITY-BTIF)


def compare_volume(app, image, symbols, pointers):
    saved = (None, None)
    for _ in range(2):
        pair = VolumeBoot(app=app), VolumeBoot(app=image)
        pair[1].symbols.update(symbols)
        result = tuple(cpu.launch_volume(data) for cpu, data in zip(pair, saved, strict=True))
        compare_state(*pair, pointers)
        require(result[0] == result[1], "NOR contents")
        require(saved[0] is None or result == saved, "Restart changed storage")
        saved = result
    print("Shared NOR map, delayed writes, pending IRQs and read-only restart match")
