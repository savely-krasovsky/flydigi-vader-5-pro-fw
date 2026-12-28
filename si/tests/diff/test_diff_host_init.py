"""Step the Classic/LE startup sequencer and compare every HCI byte."""

from itertools import product
from random import Random

from addresses import at, field, size
from board import CONTROLLER, Board, controller
from machine import require
from test_diff_kernel import KernelPair

HOST = 0x18200
INFO = at("hci_info")
STATE = field("HciHost.state")
COMMAND = field("HciHost.command")
PEER = field("Controller.peer_address")


def put(state, **fields):
    """Set fields of a Controller that the test keeps as bytes. A path goes in
    as **{"vm.next": 1}."""
    for name, value in fields.items():
        start, length = field(f"Controller.{name}"), size(f"Controller.{name}")
        if not isinstance(value, bytes):
            value = (value & (1 << 8 * length) - 1).to_bytes(length, "little")
        require(len(value) == length, f"{name} takes {length} bytes")
        state[start:start + length] = value


class Host(Board):
    observe_incoming = False
    observe_page = False
    replace_name = False
    page_change = None
    advertising_peer = None
    replace_host = None
    replace_step = None

    def run(self, count):
        if self.page_change is not None:
            steps = super().run(1)
            if self.read(self.call_stack - 26 + self.page_change, "B")[0]:
                self.store(controller("peer_address"), b"123456")
                self.page_change = None
            return steps
        if not (self.observe_incoming or self.observe_page):
            return super().run(count)
        steps = super().run(1)
        if self.observe_page:
            flags, = self.read(controller("flags"), "I")
            if flags & (1 << 19):
                require(not flags & (1 << 20), "Page before peer connection")
                self.write(controller("flags"), "I", flags & ~(1 << 19))
                self.observe_page = False
        if self.observe_incoming and self.read(controller("mode_request"), "B") == (1,):
            require(self.read(HOST + STATE, "BB") == (2, 36),
                    "Incoming link before host activation")
            self.write(HOST + STATE, "BB", 1, 0)
            self.observe_incoming = False
        return steps

    def fill(self, dst, value, size, unused):
        if self.advertising_peer is not None and size == 6:
            require(dst == self.call_stack - self.advertising_peer and not value,
                    "Undirected advertising peer workspace")
            self.advertising_peer = None
        return super().fill(dst, value, size, unused)

    def hci_send(self, kind, address, size, unused):
        super().hci_send(kind, address, size, unused)
        if self.replace_host is not None:
            self.write(controller("host"), "I", self.replace_host)
            self.replace_host = None
        if self.replace_step is not None:
            self.write(controller("advertising_step"), "B", self.replace_step)
            self.replace_step = None

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if dst == self.at(controller("advertisement")):
            self.event("name", src == dst, size)
            if self.replace_name:
                self.write(controller("name_size"), "B", 3)
                self.replace_name = False
        return result

    def __init__(self, **options):
        super().__init__(**options)
        self.hook("radio_random_page", self.page)

    def page(self, address, timeout, *_):
        self.event("page", self.load(address, 6), timeout)


class StartupHost(Host):
    def page(self, address, timeout, *_):
        require(address == self.call_stack - 26, "Initial page address workspace")
        super().page(address, timeout)


def test_host_init(elf, app):
    pair = KernelPair(elf, app, ((HOST, 24), (INFO, 172), (CONTROLLER, 1440)), StartupHost)
    rng = Random(0x1E0F6BE)

    def issue(state, step):
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(controller("host"), "I", HOST)
            cpu.write(HOST + STATE, "BB", 1, step)
            if step == 18:
                cpu.advertising_peer = 32
        pair.call("host_initialize", budget=30000)
        require(all(cpu.advertising_peer is None for cpu in pair.both), "Advertising workspace")
        events = pair.factory.events
        require(events == pair.rebuilt.events,
                f"Host step {step}: {events} != {pair.rebuilt.events}")
        return [event[2] for event in events if event[0] == "hci"]

    for mode, alternate, restart, length in product((15, 18, 19, 20), (0, 1), (0, 1), (0, 21)):
        state = bytearray(rng.randbytes(1440))
        put(state, alternate_peer=alternate, mode=mode, reconnect=restart, name_size=length)
        for step in (*range(32), 33, 36, 255):
            packets = issue(state, step)
            if step & 1 or step > 32:
                require(not packets, "Waiting for completion")
                continue
            require(pair.factory.read(HOST + COMMAND, "B") == (21 if step == 18 else step+1,),
                    "Next state")
            if step == 18:
                require([p[:2] for p in packets] == [b"\x06\x20", b"\x08\x20"], "Paired LE setup")
            if step == 22:
                copy = ("name", bool(length), length or 13)
                require(pair.factory.events[0] == copy, "Scan response source")
            if step == 26:
                expected = {15: b"       " if alternate else b"Gamepad",
                            19: b"Xbox Wireless Controller"}
                require(packets[0][3:].rstrip(b"\0") == expected.get(mode, b"Pro Controller"),
                        "Local name")
            if step == 30:
                require(len(packets[0]) == 244, "240-byte EIR")
    for mode, connect, incoming, enabled, request in product((15, 18, 19, 20), (0, 1), (0, 1, 2),
                                                             (0, 1), (0, 1)):
        state = bytearray(rng.randbytes(1440))
        put(state, mode=mode, incoming_link=incoming, connect_enabled=enabled,
            mode_flags=request << 16, **{"flashplay.connect": connect})
        packets = issue(state, 32)
        require(pair.factory.read(HOST + STATE, "BB") == (2, 36), "Host active")
        if connect:
            require(not packets, "Flashplay already connecting")
        elif incoming == 1:
            require(packets[-1] == b"\x1a\x0c\x01\x03", "Page and inquiry scans")
        elif mode == 18 and request:
            require(("page", bytes(state[PEER:PEER+6][::-1]), 1400) in pair.factory.events,
                    "Initial Switch page")

    # The completion step applies to the host installed by the transport,
    # even if the previous instance started the command.
    other = HOST + size("HciHost")
    for cpu in pair.both:
        cpu.replace_host = other
        cpu.write(other + COMMAND, "B", 0)
    issue(bytes(1440), 6)
    for cpu in pair.both:
        require(cpu.read(HOST + COMMAND, "B") == (6,) and cpu.read(other + COMMAND, "B") == (7,),
                "Pending command follows the active host")

    # The host enters active state both before and after advertising the
    # incoming connection to the Bluetooth worker.
    state = bytearray(1440)
    put(state, mode=18, incoming_link=1)
    for cpu in pair.both:
        cpu.observe_incoming = True
    issue(state, 32)
    for cpu in pair.both:
        require(not cpu.observe_incoming and cpu.read(HOST + STATE, "BB") == (2, 36),
                "Activation repeated at startup completion")

    put(state, name_size=21)
    for cpu in pair.both:
        cpu.replace_name = True
    packet, = issue(state, 22)
    require(packet[3] == 3 and all(not cpu.replace_name for cpu in pair.both),
            "Name length sampled again after ROM transfer")

    put(state, incoming_link=0, mode_flags=1 << 16)
    for cpu in pair.both:
        cpu.observe_page = True
    issue(state, 32)
    for cpu in pair.both:
        require(not cpu.observe_page and cpu.read(controller("flags"), "I") == (1 << 20,),
                "Page acknowledgment retained")

    # Only the low LAP pair has been read when the first page address
    # byte lands on the stack. The next four form a second snapshot.
    put(state, peer_address=b"ABCDEF")
    for index in range(6):
        for cpu in pair.both:
            cpu.store(cpu.call_stack - 26, bytes(6))
            cpu.page_change = index
        issue(state, 32)
        require(all(cpu.page_change is None for cpu in pair.both), "Initial page copy")
        expected = b"FE4321" if index < 2 else b"FEDCBA"
        require(("page", expected, 1400) in pair.factory.events, "Peer update during initial page")
    return pair.results()


def test_restart(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 1440),), Host)
    rng = Random(0x1E0ADBC)
    for _ in range(12):
        state = rng.randbytes(1440)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
        pair.call("host_restart")
        require(pair.factory.events == pair.rebuilt.events ==
                [("post", b"btstack", 0x400004, 0, 0)],
                "Host start message")
    for step, handle, reason, incoming, pairing, length in product(
            (*range(7), 255), (0x50, 0x150), (8, 19), (0, 1), (2, 3), (0, 21)):
        state = bytearray(rng.randbytes(1440))
        put(state, advertising_step=step, incoming_link=incoming, name_size=length,
            le_handle=handle)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(at("board", "pairing"), "B", pairing)
            cpu.write(HOST, "BBBHB", 5, 4, 0, 0x50, reason)
            if step == 0 and handle == 0x50:
                cpu.advertising_peer = 38
        pair.call("host_resume_advertising", HOST, budget=12000)
        require(all(cpu.advertising_peer is None for cpu in pair.both), "Resume workspace")
        require(pair.factory.events == pair.rebuilt.events, "Advertising sequence")
        expected = (6, 8, 9, 10)[step:] if handle == 0x50 else ()
        require(tuple(e[2][0] for e in pair.factory.events if e[0] == "hci") == expected,
                "LE advertising opcodes")

    # Retire the live step after each HCI command. A replacement of 255
    # wraps to zero and sends the whole sequence again. Step four sends
    # nothing and advances the recorded state to five.
    commands = (6, 8, 9, 10)
    for step, replacement in product(range(len(commands)), (0, 1, 2, 3, 4, 5, 254, 255)):
        state = bytearray(1440)
        put(state, advertising_step=step, le_handle=0x50)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(HOST, "BBBHB", 5, 4, 0, 0x50, 19)
            cpu.replace_step = replacement
        pair.call("host_resume_advertising", HOST, budget=20000)
        following = (replacement + 1) & 255
        expected = (commands[step], *commands[following:])
        for cpu in pair.both:
            require(cpu.replace_step is None and cpu.read(controller("advertising_step"), "B") ==
                    (max(following, 5),),
                    "Advertising completion after transport callback")
            require(tuple(e[2][0] for e in cpu.events if e[0] == "hci") == expected,
                    "Resume sequence after step replacement")
        require(pair.factory.events == pair.rebuilt.events, "Resumed HCI payloads")
    return pair.results()
