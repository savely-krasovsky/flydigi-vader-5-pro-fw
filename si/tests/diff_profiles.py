"""Compare the stored host selection and axis calibration at dongle startup."""

import itertools
import random

from board import CONTROLLER
from diff_memory import MemoryPair
from machine import RETURN, require
from records import Records


class Profiles(Records):
    def restore(self):
        if not self.tracing:
            self.call("profiles_restore")
            return
        # The reads are inlined between boot defaults and the HCI reset.
        c = self.cpu
        c.set_reg("sp", self.call_stack-188)
        c.set_reg("rets", RETURN)
        c.set_reg(5, CONTROLLER)
        c.set_reg(9, CONTROLLER+1324)
        c.set_reg(1, CONTROLLER+1324)
        c.pc = 0x1E03708
        c.add_breakpoint(0x1E038AC)
        self.events.clear()
        self.resume(c.pc, 5000, (0x1E038AC,))
        require(c.pc == 0x1E038AC, "Completed profile reads")


def compare(elf, app):
    rng = random.Random(0x1E03708)
    pair = MemoryPair(elf, app, ((CONTROLLER, 6000), (0x2960, 1)), Profiles)
    for valid, mode, option, alternate in itertools.product(
            (False, True), (0, 14, 15, 16, 17, 18, 19, 20, 21, 255), (0, 5), (0, 1, 255)):
        state = rng.randbytes(6000)
        profile = bytes([0x53 if valid else 0x55, mode, option, alternate])
        records = {104: rng.randbytes(382), 116: rng.randbytes(22), 119: rng.randbytes(88),
                   120: profile, 123: bytes([0x55])+rng.randbytes(23),
                   126: bytes([0x55 if alternate else 0])+rng.randbytes(51),
                   118: bytes([0x53 if option else 0])+rng.randbytes(53), 117: rng.randbytes(2)}
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.records.update(records)
        pair.call("profiles_load_peers", 0x1E02F5E)
        for cpu in pair.both:
            require(cpu.load(CONTROLLER+5368, 380) == records[104][2:], "All ten LE peers")
            cpu.restore()
        pair.check("profiles_restore")
        a, b = pair.both
        require(a.events == b.events and [e[1] for e in a.events] == [126, 116, 119, 120, 123, 118, 117],
                "Startup reads")
        selected = mode if valid else 18
        slot = {19: 0, 18: 1, 15: 3 if alternate else 2}.get(selected)
        peer = records[116] if slot is None else records[119][22*slot:22*slot+22]
        require(a.load(CONTROLLER+772, 16) + a.load(CONTROLLER+626, 6) == peer, "Active peer")
        require(a.load(CONTROLLER+5890, 32) == (records[126][4:36] if alternate else bytes(32)),
                "Flashplay profile validation")
        require(a.load(CONTROLLER+658, 24) == (records[118][26:50] if option else state[658:682]),
                "Stick calibration validation")
        require(a.read(CONTROLLER+92, "B") == (selected if selected in (15, 18, 19, 20) else 18,),
                "Restored mode")
    return pair.results()
