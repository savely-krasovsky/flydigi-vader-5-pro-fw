"""Step the Classic/LE startup sequencer and compare every HCI byte."""

from itertools import product
from random import Random
from struct import pack_into

from board import Board, CONTROLLER
from diff_kernel import KernelPair
from machine import require

HOST = 0x18200
INFO = 0x4D58


class Host(Board):
    observe_incoming = False
    observe_page = False
    replace_name = False

    def run(self, count):
        if not (self.observe_incoming or self.observe_page):
            return super().run(count)
        steps = super().run(1)
        if self.observe_page:
            flags, = self.read(CONTROLLER+328, "I")
            if flags & (1 << 19):
                require(not flags & (1 << 20), "Page before peer connection")
                self.write(CONTROLLER+328, "I", flags & ~(1 << 19))
                self.observe_page = False
        if self.observe_incoming and self.read(CONTROLLER+97, "B") == (1,):
            require(self.read(HOST+8, "BB") == (2, 36), "Incoming link before host activation")
            self.write(HOST+8, "BB", 1, 0)
            self.observe_incoming = False
        return steps

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if dst == CONTROLLER+1376:
            self.event("name", src == dst, size)
            if self.replace_name:
                self.write(CONTROLLER+64, "B", 3)
                self.replace_name = False
        return result

    def __init__(self, **options):
        super().__init__(**options)
        self.hook(self.symbols.get("radio_random_page", 0x1E21C3E), self.page)

    def page(self, address, timeout, *_):
        self.event("page", self.load(address, 6), timeout)


def compare(elf, app):
    pair = KernelPair(elf, app, ((HOST, 12), (INFO, 172), (CONTROLLER, 1440)), Host)
    rng = Random(0x1E0F6BE)

    def issue(state, step):
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(CONTROLLER+508, "I", HOST)
            cpu.write(HOST+8, "BB", 1, step)
        pair.call("host_initialize", 0x1E0F6BE, budget=30000)
        events = pair.factory.events
        require(events == pair.rebuilt.events, f"Host step {step}: {events} != {pair.rebuilt.events}")
        return [event[2] for event in events if event[0] == "hci"]

    for mode, alternate, restart, length in product((15, 18, 19, 20), (0, 1), (0, 1), (0, 21)):
        state = bytearray(rng.randbytes(1440))
        state[41], state[92], state[436], state[64] = alternate, mode, restart, length
        for step in (*range(32), 33, 36, 255):
            packets = issue(state, step)
            if step & 1 or step > 32:
                require(not packets, "Waiting for completion")
                continue
            require(pair.factory.read(HOST+9, "B") == (21 if step == 18 else step+1,), "Next state")
            if step == 18:
                require([p[:2] for p in packets] == [b"\x06\x20", b"\x08\x20"], "Paired LE setup")
            if step == 22:
                copy = ("name", bool(length), length or 13)
                require(pair.factory.events[0] == copy, "Scan response source")
            if step == 26:
                expected = {15: b"       " if alternate else b"Gamepad", 19: b"Xbox Wireless Controller"}
                require(packets[0][3:].rstrip(b"\0") == expected.get(mode, b"Pro Controller"), "Local name")
            if step == 30:
                require(len(packets[0]) == 244, "240-byte EIR")
    for mode, connect, incoming, enabled, request in product((15, 18, 19, 20), (0, 1), (0, 1, 2),
                                                             (0, 1), (0, 1)):
        state = bytearray(rng.randbytes(1440))
        state[92], state[1327], state[101], state[62] = mode, connect, incoming, enabled
        pack_into("<I", state, 360, request << 16)
        packets = issue(state, 32)
        require(pair.factory.read(HOST+8, "BB") == (2, 36), "Host active")
        if connect:
            require(not packets, "Flashplay already connecting")
        elif incoming == 1:
            require(packets[-1] == b"\x1a\x0c\x01\x03", "Page and inquiry scans")
        elif mode == 18 and request:
            require(("page", bytes(state[626:632][::-1]), 1400) in pair.factory.events,
                    "Initial Switch page")

    # The host enters active state both before and after advertising the
    # incoming connection to the Bluetooth worker.
    state = bytearray(1440)
    state[92], state[101] = 18, 1
    for cpu in pair.both:
        cpu.observe_incoming = True
    issue(state, 32)
    for cpu in pair.both:
        require(not cpu.observe_incoming and cpu.read(HOST+8, "BB") == (2, 36),
                "Activation repeated at startup completion")

    state[64] = 21
    for cpu in pair.both:
        cpu.replace_name = True
    packet, = issue(state, 22)
    require(packet[3] == 3 and all(not cpu.replace_name for cpu in pair.both),
            "Name length sampled again after ROM transfer")

    state[101] = 0
    pack_into("<I", state, 360, 1 << 16)
    for cpu in pair.both:
        cpu.observe_page = True
    issue(state, 32)
    for cpu in pair.both:
        require(not cpu.observe_page and cpu.read(CONTROLLER+328, "I") == (1 << 20,),
                "Page acknowledgment retained")
    return pair.results()


def compare_restart(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 1440),), Host)
    rng = Random(0x1E0ADBC)
    for _ in range(12):
        state = rng.randbytes(1440)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
        pair.call("host_restart", 0x1E0ADBC)
        require(pair.factory.events == pair.rebuilt.events == [("post", b"btstack", 0x400004, 0, 0)],
                "Host start message")
    for step, handle, reason, incoming, pairing, length in product(
            (*range(7), 255), (0x50, 0x150), (8, 19), (0, 1), (2, 3), (0, 21)):
        state = bytearray(rng.randbytes(1440))
        state[87], state[101], state[64] = step, incoming, length
        pack_into("<H", state, 194, handle)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(0x29BC, "B", pairing)
            cpu.write(HOST, "BBBHB", 5, 4, 0, 0x50, reason)
        pair.call("host_resume_advertising", 0x1E0FBA0, HOST, budget=12000)
        require(pair.factory.events == pair.rebuilt.events, "Advertising sequence")
        expected = (6, 8, 9, 10)[step:] if handle == 0x50 else ()
        require(tuple(e[2][0] for e in pair.factory.events if e[0] == "hci") == expected, "LE advertising opcodes")
    return pair.results()
