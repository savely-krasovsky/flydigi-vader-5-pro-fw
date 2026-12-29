"""Run the real controller task from RF setup through queued messages."""

import struct

from addresses import at, field, size
from machine import RETURN, require
from test_diff_classic_start import CONTROLLER_STATE, ControllerPort
from test_diff_le import SLOTS, radio_pair
from test_diff_le_adv import PEER
from test_diff_radio_pll import TRIM, RadioPort

NAME = at("controller_name")
WORDS, LINK = 0x18300, 0x18C00


class TaskPort(RadioPort, ControllerPort):
    def request_ready(self):
        # Let the controller drain the request while the launcher is about
        # to pend. Keep the two task stacks and return addresses separate.
        c = self.cpu
        c.set_reg("sp", 0x19000)
        c.set_reg("rets", RETURN)
        c.pc = self.symbols["controller_wait_ready"]
        post = self.symbols["os_taskq_post_type"]
        stops = (post, post + 0x2000000)
        for pc in stops:
            c.add_breakpoint(pc)
        self.resume(c.pc, 30000, stops)
        for pc in stops:
            c.del_breakpoint(pc)
        name = self.symbols["controller_name"]
        require(c.pc in stops and tuple(c.r[:3]) == (name, 0x40000C, 1), "Ready message")
        require(self.load(name, 9) == b"btctrler\0", "Controller task name")
        source = c.r[3]
        require(self.read(source, "I") == (source,), "Semaphore queue head is the message")
        wait = self.symbols["semaphore_wait"]
        stops = (wait, wait + 0x2000000)
        for pc in stops:
            c.add_breakpoint(pc)
        self.resume(c.pc, 30000, stops)
        require(c.pc in stops and c.r[1] == 0, "Wait indefinitely for controller")
        self.launcher = c.pc, c.r, c.get_reg("sp"), c.get_reg("rets")
        self.ready = c.r[0]
        require(self.ready == source, "Post the same semaphore the launcher waits on")
        require(self.read(self.ready + field("Queue.count"), "I") == (0,),
                "No early acknowledgement")

    def finish_launch(self):
        c = self.cpu
        c.pc, regs, stack, link = self.launcher
        for i, value in enumerate(regs):
            c.set_reg(i, value)
        c.set_reg("sp", stack)
        c.set_reg("rets", link)
        self.call_stack = 0x19000
        require(self.resume(c.pc, 30000) == 1, "Received acknowledgement")

    def start(self):
        wait = self.symbols["task_wait"]
        self.stops = (wait, wait + 0x2000000)
        for pc in self.stops:
            self.cpu.add_breakpoint(pc)
        self.cpu.set_reg("sp", self.call_stack)
        self.cpu.set_reg("rets", RETURN)
        self.cpu.pc = self.symbols["controller_task"]
        self.receive_next()

    def receive_next(self):
        self.resume(self.cpu.pc, 500000, self.stops)
        require(self.cpu.pc in self.stops, "Controller mailbox wait")
        require(self.cpu.r[0] == self.call_stack-64, "Sixteen-word controller inbox")


def test_controller_task(elf, app):
    pair = radio_pair(elf, app, TaskPort)
    pair.windows += (*CONTROLLER_STATE, (at("command_memory"), 512), (TRIM, size("RadioTrim")),
                     (LINK, size("RadioLink")))
    pair.call("mailbox_init")
    require(pair.call("controller_wait_ready", result=True) == 0, "No controller")
    pair.call("controller_launch", budget=30000)
    pair.follow_task(pair.call("task_find", pair.address("controller_name"), result=True))
    for cpu in pair.both:
        cpu.request_ready()
        cpu.records[93], cpu.records[110] = bytes(20), bytes(6)
        cpu.store(at("radio_config", "bank_limit"), b"\xff"*32)
        cpu.write(at("radio_config", "cycles_per_us"), "B", 1)
    pair.check("Controller readiness request")
    messages = [(0x400008, b""), (0x40000a, b""),
                (0xff, struct.pack("<15I", *range(15))),
                (0x400006, struct.pack("<IHHBBB6sBB", 0x2006, 32, 160, 0, 0, 0, PEER, 7, 0)),
                (0x400006, struct.pack("<IB4s", 0x2008, 4, b"SI36")),
                (0x400006, struct.pack("<II", 0x200a, 1)),
                (0x400006, struct.pack("<II", 0x200a, 0)),
                (0x400002, struct.pack("<II", 0xc1a, 0)),
                (0x400001, struct.pack("<III", LINK, 1, 1)),
                # Ask the newly connected peripheral to switch to the central role.
                # Each image has its own address of the connection.
                (0x400003, struct.pack("<III", 0, 0x080b, 0))]
    name = pair.address("controller_name")
    for kind, body in messages:
        for cpu in pair.both:
            cpu.store(WORDS, body.ljust(48, b"\0"))
            if kind == 0x400003:
                cpu.write(WORDS, "I", at("connections"))
        require(not pair.call("os_taskq_post_type", name, kind, (len(body)+3)//4, WORDS,
                              result=True), "Controller message")
    for cpu in pair.both:
        cpu.start()
        # Both workers are ready after registration. Model the pending
        # flag set by the wake callback before the first dispatch.
        cpu.write(at("controller_pending"), "B", 1)
        require(cpu.events == [("read", 110, 6), ("read", 93, 20)], "Radio startup")
    pair.check("Controller entry")
    for cpu in pair.both:
        cpu.receive_next()
        require(cpu.read(at("controller_pending"), "B") == (0,), "Controller workers idle")
        require(cpu.read(cpu.ready + field("Queue.count"), "I") == (1,), "Ready notification")
    pair.check("Controller acknowledgement")
    for kind, body in messages:
        for cpu in pair.both:
            cpu.receive_next()
        pair.check("Controller message")
        if kind == 0x400001:
            require(pair.factory.read(at("connections", "[0].handle"), "H") == (48,),
                    "Incoming Classic handle")
            require(pair.factory.read(at("connections", "[0].link"), "I") == (LINK,),
                    "Incoming Classic link")
            require(pair.factory.read(at("connections", "[0].role"), "BB") == (1, 0),
                    "Initial Classic role")
        if kind == 0x400003:
            require(pair.factory.read(at("connections", "[0].role"), "BB") == (1, 1),
                    "Deferred role switch")
        if kind == 0x400006 and body[:4] == struct.pack("<I", 0x200a):
            require(bool(pair.factory.read(SLOTS, "I")[0]) == bool(body[4]), "LE advertising")
    for cpu in pair.both:
        cpu.finish_launch()
    pair.check("Release readiness semaphore")
    return pair.results()
