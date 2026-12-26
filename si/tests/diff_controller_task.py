"""Run the real controller task from RF setup through queued messages."""

import struct

from diff_classic_start import ControllerPort, EXCHANGE, GROUP, LAYER, STATE
from diff_le import SLOTS, radio_pair
from diff_le_adv import PEER
from diff_radio_pll import CONFIG, TRIM, RadioPort
from machine import RETURN, require

NAME = 0x1E1645E
READY, WORDS, LINK = 0x18200, 0x18300, 0x18C00


class TaskPort(RadioPort, ControllerPort):
    def start(self):
        wait = self.symbols.get("task_wait", 0x2646)
        self.stops = (wait, wait + 0x2000000)
        for pc in self.stops:
            self.cpu.add_breakpoint(pc)
        self.cpu.set_reg("sp", self.call_stack)
        self.cpu.set_reg("rets", RETURN)
        self.cpu.pc = self.symbols.get("controller_task", 0x1E18032)
        self.receive_next()

    def receive_next(self):
        self.resume(self.cpu.pc, 500000, self.stops)
        require(self.cpu.pc in self.stops, "Controller mailbox wait")


def compare(elf, app):
    pair = radio_pair(elf, app, TaskPort)
    pair.windows += ((GROUP, 184), (LAYER, 556), (0x4DF8, 180), (0x4F58, 24), (TRIM, 20),
                     (0xE570, 8), (0xE57C, 40), (0xE5A8, 516), (0x11694, 0x1E8),
                     (EXCHANGE, 5128), (STATE, 104), (0x11394, 288), (READY, 80), (LINK, 280),
                     (0x114C4, 88), (0xA95C, 15360))
    pair.call("mailbox_init", 0x279C)
    pair.call("task_launch", 0x1E29986, 0x1DF0000, NAME, budget=30000)
    pair.call("semaphore_create", 0x2424, READY, 0)
    for cpu in pair.both:
        cpu.write(0xE570, "I", 0x1E17BE8)
        cpu.records[93], cpu.records[110] = bytes(20), bytes(6)
        cpu.store(CONFIG+24, b"\xff"*32)
        cpu.write(CONFIG+11, "B", 1)
    messages = [(0x40000c, struct.pack("<I", READY)), (0x400008, b""), (0x40000a, b""),
                (0xff, b""), (0x400006, struct.pack("<IHHBBB6sBB", 0x2006, 32, 160, 0, 0, 0, PEER, 7, 0)),
                (0x400006, struct.pack("<IB4s", 0x2008, 4, b"SI36")),
                (0x400006, struct.pack("<II", 0x200a, 1)),
                (0x400006, struct.pack("<II", 0x200a, 0)),
                (0x400002, struct.pack("<II", 0xc1a, 0)),
                (0x400001, struct.pack("<III", LINK, 1, 1))]
    for kind, body in messages:
        for cpu in pair.both:
            cpu.store(WORDS, body.ljust(48, b"\0"))
        require(not pair.call("task_post", 0x259E, NAME, kind, (len(body)+3)//4, WORDS,
                              result=True), "Controller message")
    for cpu in pair.both:
        cpu.start()
        # Both workers are ready after registration. Model the pending
        # flag set by the wake callback before the first dispatch.
        cpu.write(0xE574, "B", 1)
        require(cpu.events == [("read", 110, 6), ("read", 93, 20)], "Radio startup")
    pair.check("Controller entry")
    for kind, body in messages:
        for cpu in pair.both:
            cpu.receive_next()
        pair.check("Controller message")
        if kind == 0x40000c:
            require(pair.factory.read(0xE574, "B") == (0,), "Controller workers idle")
            require(pair.factory.read(READY+56, "I") == (1,), "Ready notification")
        if kind == 0x400001:
            require(pair.factory.read(0x11394+88, "H") == (48,), "Incoming Classic handle")
            require(pair.factory.read(0x11394+116, "I") == (LINK,), "Incoming Classic link")
        if kind == 0x400006 and body[:4] == struct.pack("<I", 0x200a):
            require(bool(pair.factory.read(SLOTS, "I")[0]) == bool(body[4]), "LE advertising")
    return pair.results()
