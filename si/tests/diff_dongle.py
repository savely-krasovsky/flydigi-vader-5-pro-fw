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
