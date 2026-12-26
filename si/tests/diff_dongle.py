"""Compare the board identity, USB pads and persisted state before task launch."""

import itertools
import random

from board import BOARD, CONTROLLER
from board_io import WAKE_SAMPLES
from bus import Bus
from diff_memory import MemoryPair
from diff_user_config import BT
from machine import RETURN, require
from records import Records

LE_ADDRESS = 0x4E0C


class Dongle(Bus):
    def record_read(self, *args):
        return Records.read_record(self, *args)

    def startup(self):
        if not self.tracing:
            self.call("dongle_identify")
            self.call("dongle_restore", budget=30000)
            return
        c = self.cpu
        c.set_reg("sp", self.call_stack-188)
        c.set_reg("rets", RETURN)
        c.set_reg(8, 0x1E14578)
        c.pc = 0x1E03594
        c.add_breakpoint(0x1E038B0)
        self.events.clear()
        self.terminated = False
        self.resume(c.pc, 30000, (0x1E038B0,))
        require(c.pc == 0x1E038B0, "Completed boot records")


def compare(elf, app):
    rng = random.Random(0x1E03594)
    windows = ((BOARD, 108), (CONTROLLER-8, 6016), (LE_ADDRESS, 6), (WAKE_SAMPLES, 1))
    pair = MemoryPair(elf, app, windows, Dongle)
    for suffix, mode, wake in itertools.product((0, 221, 222, 255), (15, 18, 19, 20, 0), (False, True)):
        address = rng.randbytes(4) + bytes((suffix, 255-suffix))
        state = rng.randbytes(6000)
        records = {key: rng.randbytes(size) for key, size in
                   ((104, 382), (125, 16), (122, 192), (126, 52), (116, 22), (119, 88),
                    (123, 24), (118, 54), (117, 2))}
        records[120] = bytes((0x53, mode, 1, suffix))
        pins = rng.getrandbits(32)
        for cpu in pair.both:
            cpu.records = records.copy()
            cpu.store(BOARD, state[:108])
            cpu.store(CONTROLLER, state)
            cpu.store(BT+32, address)
            cpu.write(WAKE_SAMPLES, "B", 17)
            cpu.pins[0] = 0 if wake else 0x8000
            cpu.regs[0x1E5100] = cpu.regs[0x1E1800] = pins
            cpu.io.clear()
            cpu.startup()
        pair.check("Dongle startup")
        a, b = pair.both
        require(a.events == b.events and a.io == b.io, "Read sequence, wake event and USB pads")
        require(a.load(LE_ADDRESS, 6) ==
                address[:4] + bytes((v+34) & 255 for v in address[4:]), "Independent address carry")
        require(a.load(CONTROLLER+1376, 21) == b"\x14\x09Flydigi Vader 5 Pro", "GAP name")
        require(a.read(CONTROLLER+88, "B") == (48,), "HCI reset after profile restore")
        require(a.read(CONTROLLER+288, "I") == (0,), "Startup buttons consumed")
    return pair.results()


def compare_boot(elf, app):
    from collections import Counter
    from bus import DMA_HANDLER, DMA_IRQ, LED_SPI, PENDING, PORT_HANDLER, PORT_IRQ
    from diff_application import AppBoot, load_image
    from diff_classic_start import ControllerPort, EXCHANGE
    from diff_le import EXCHANGE as LE_EXCHANGE
    from diff_radio_pll import RadioHardware
    from files import entry
    from kernel import RUNNING
    from machine import IDLE, VECTORS
    from nor import VM_DATA

    class Boot(AppBoot, RadioHardware, ControllerPort):
        def mmio(self, address, width, write, value):
            result = super().mmio(address, width, write, value)
            if write and address == LED_SPI+8:
                self.regs[LED_SPI] |= PENDING
            return result

        def launch(self):
            from bus import REGISTERS
            # Populate the emulated VM, leaving the complete record route
            # and the flash reads in the target. Zero radio trims have valid CRCs.
            lengths = ((21, 32), (104, 382), (125, 16), (122, 192), (126, 52), (116, 22),
                       (119, 88), (120, 4), (123, 24), (118, 54), (117, 2), (110, 6), (93, 20))
            records = {k: bytes((k+i) & 255 for i in range(n)) for k, n in lengths}
            records.update({93: bytes(20), 110: bytes(6)})
            self.store(VM_DATA+4, b"".join(entry(k, data) for k, data in records.items()))
            self.start()
            c = self.cpu
            c.del_breakpoint(c.pc)
            self.regs[0x1E5004] = 1 << 15
            for address in REGISTERS:
                self.regs.setdefault(address, 0)
            target = self.symbols.get("user_task", 0x1E0A76E)
            c.add_breakpoint(target)
            for tick in range(8):
                if self.resume(c.pc, 3000000, (target,), allow_idle=True) == target:
                    break
                require(c.status == IDLE, "Expected idle before system tick")
                c.irq_line(3, 1)
                self.run(1)
                c.irq_line(3, 0)
            require(c.pc == target and tick == 4, "Dispatch user task")
            current, = self.read(RUNNING, "I")
            require(self.load(current+8, 10) == b"user_main\0", "Running user task")
            c.del_breakpoint(target)
            host = self.symbols.get("host_task", 0x1E1311C)
            c.add_breakpoint(host)
            require(self.resume(c.pc, 300000, (host,)) == host, "Dispatch host after user task")
            current, = self.read(RUNNING, "I")
            require(self.load(current+8, 8) == b"btstack\0", "Running Bluetooth host")
            c.del_breakpoint(host)
            main = self.symbols.get("bluetooth_task", 0x1E0B4C6)
            c.add_breakpoint(main)
            require(self.resume(c.pc, 300000, (main,)) == main, "Host yields to Bluetooth main")
            current, = self.read(RUNNING, "I")
            require(self.load(current+8, 12) == b"btmainstack\0", "Running Bluetooth main")
            for line, name, pc in ((PORT_IRQ, "bus_port_irq", PORT_HANDLER),
                                   (DMA_IRQ, "bus_dma_irq", DMA_HANDLER)):
                require(self.read(VECTORS+4*line, "I") == (self.symbols.get(name, pc),), name)
            require(self.read(CONTROLLER+372, "I") == (self.symbols.get("bus_select", 0x1E0413A),),
                    "Main selection callback")
            require(self.load(CONTROLLER+5368, 380) == records[104][2:], "Persistent peer history")
            require(self.load(CONTROLLER+626, 6) == records[119][38:44], "Switch peer")
            require(self.read(CONTROLLER+3122, "B") == (1,), "Motion enabled")

    a, b = Boot(app=app), Boot(elf=elf)
    load_image(b, elf)
    for cpu in (a, b):
        cpu.launch()
    for start, size in ((CONTROLLER, 372), (CONTROLLER+376, 5624), (0x2A35, 900),
                        (0x493C, 1028), (0x4D40, 0x218), (0x4F74, 64), (0x6A0C, 64),
                        (0x11694, 0x1E8), (0xE570, 8), (EXCHANGE, 5128), (LE_EXCHANGE, 0x2140)):
        require(a.load(start, size) == b.load(start, size), f"Startup RAM at {start:#x}")
    require(a.regs == b.regs and a.io == b.io and a.cycles == b.cycles, "Startup peripherals")
    require(a.accesses == b.accesses and a.anchors == b.anchors, "Classic and LE radio state")
    require(a.events == b.events and a.p33.accesses == b.p33.accesses, "Power and flash")
    return Counter(dongle_boot=1), a.coverage()
