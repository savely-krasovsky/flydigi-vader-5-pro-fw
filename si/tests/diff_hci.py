"""Observe packets at the host/controller callback in each firmware."""

import random

from board import Board, CONTROLLER, HCI_SEND
from diff_kernel import KernelPair
from machine import require

DESCRIPTOR, FORMAT, DATA = 0x18000, 0x18010, 0x18100


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 680), (0xE578, 4), (DESCRIPTOR, 1024)), Board)
    for machine in pair.both:
        machine.write(0xE578, "I", 0)
    pair.call("hci_set_sender", 0x1E18164, HCI_SEND)
    rng = random.Random(0x1E17C10)

    def send(name, pc, *values):
        size = pair.call(name, pc, *values, result=True)
        packets = pair.factory.events
        require(packets == pair.rebuilt.events and len(packets) == 1, f"{name} HCI packet")
        tag, kind, data = packets[0]
        require((tag, kind, len(data), data[2]) == ("hci", 1, size, size-3), name)
        return data

    for mode in range(256):
        content = rng.randbytes(680)
        for machine in pair.both:
            machine.store(CONTROLLER, content)
            machine.write(CONTROLLER+92, "B", mode)
        data = send("bluetooth_connect", 0x1E04A2E)
        require(data[3:9] == content[626:632][::-1], "Peer address")
        data = send("bluetooth_disconnect", 0x1E01D38)
        require(data[3:] == bytes((content[88], 0, 0x13)), "Disconnect parameters")

    for machine in pair.both:
        machine.store(DATA, bytes(range(256)) + bytes(256))
    for pc in (0x1E14474, *range(0x1E146E4, 0x1E1481C, 8)):
        opcode, fields = pair.factory.read(pc, "HxxI")
        length = pair.factory.strlen(fields)
        descriptor = pair.factory.load(fields, length).decode()
        values = [DATA if token in "BDENPVXZ" else 31 if token == "L" else rng.getrandbits(32)
                  for token in descriptor]
        data = send("hci_command", 0x1E17C10, pc, *values)
        require(int.from_bytes(data[:2], "little") == opcode, "HCI opcode")

    def custom(fields, *words):
        for machine in pair.both:
            machine.write(DESCRIPTOR, "II", 0xFC01, FORMAT)
            machine.store(FORMAT, fields.encode() + b"\0")
        return send("hci_command", 0x1E17C10, DESCRIPTOR, *words)

    for n in (0, 1, 2, 4, 8, 16, 32, 63):
        custom("YX", n, DATA)
        custom("LZV", n, DATA, DATA+32)
        custom("LX", n, DATA)
        custom("DYV?H", DATA, n, DATA+8, 0x4321)
    for n in (0, 1, 13, 247, 248, 249, 255, 512):
        for machine in pair.both:
            machine.store(DATA, b"x"*n + b"\0")
        data = custom("N", DATA)
        require(data[3:] == (b"x"*n)[:248].ljust(248, b"\0"), "HCI local name")
    pair.call("hci_send_acl", 0x1E17E94, DATA, 64)
    require(pair.factory.events == pair.rebuilt.events == [("hci", 2, b"x"*64)], "ACL data")
    return pair.results()


def compare_transport(elf, app):
    from diff_tasks import boot

    pair = boot(elf, app)
    host, pool, message, name = 0x18600, 0x18700, 0x18900, 0x1E1486C
    pair.windows += ((0xE570, 4), (CONTROLLER+504, 8), (DESCRIPTOR, 0xA00))
    pair.call("task_launch", 0x1E29986, 0x1DF0000, name)
    pair.call("buffer_init", 0x1E2AFD6, pool, 512, result=True)
    for machine in pair.both:
        machine.write(CONTROLLER+508, "I", host)
        machine.write(host, "III", pool, pool, 1)
        machine.store(DATA, bytes(range(256)))
        machine.store(FORMAT, b"12lB\0")
    for transport in (0, DESCRIPTOR, 0x1E17BE8):
        for machine in pair.both:
            machine.write(0xE570, "I", transport)
        pair.call("transport_send", 0x1E17EA4, 2, DATA, 0x11234)
    pair.call("task_wait", 0x2646, message, result=True)
    require(pair.factory.read(message, "3I") == (0x400002, DATA, 0x1234), "Host ACL message")
    for kind in (0, 1, 3, 5, 255):
        pair.call("h4_write", 0x1E18172, kind, DATA, 12, result=True)
    for count in (0, 1, 5, 16, 127, 244, 248):
        for complete in (False, True):
            args = (FORMAT, 0xA5, 0x1234, count, DATA)
            if complete:
                pair.call("hci_command_complete", 0x1E17FEA, 0x2016, *args)
                packet = bytes([14, count+7, 1, 0x16, 0x20])
            else:
                pair.call("hci_event", 0x1E17EB8, 0xFF, *args)
                packet = bytes([0xFF, count+4])
            packet += bytes([0xA5, 0x34, 0x12, count]) + bytes(range(count))
            pair.call("task_wait", 0x2646, message, result=True)
            require(pair.factory.read(message, "I") == (0x400001,), "Host event message")
            event = pair.call("buffer_pop", 0x1E2B12A, pool, result=True)
            require(pair.factory.load(event, 1+len(packet)) == bytes([len(packet) & 255])+packet,
                    "HCI queue length and payload")
            pair.call("buffer_release", 0x1E2AD56, event)
    pair.windows += ((0x4D58, 162),)
    for cpu in pair.both:
        cpu.write(0x4D60, "BxxxB", 1, 2)
        cpu.write(DATA, "H", 0xF123)
    pair.call("hci_init_version", 0x1E17FDC)
    require(pair.factory.read(0x4D60, "BxxxB") == (10, 10), "HCI version")
    total = 0
    for offset in (0, 1, 4, 64, 250):
        pair.call("hci_set_address", 0x1E20B36, DATA+offset)
        addr = pair.factory.load(DATA+offset, 6)
        total = (total+sum(addr)) & 255
        require(pair.factory.load(0x4DCA, 7) == bytes([total])+addr, "Local address")

    for opcode in (*range(0x1400, 0x140B), 0x1001, 0x1005):
        if opcode >> 10 == 5:
            handled = pair.call("hci_read_status", 0x1E20ABC, opcode, DATA, result=True)
        else:
            handled = pair.call("hci_read_buffers", 0x1E20A8A, opcode, result=True)
        require(handled == (opcode in (0x1403, 0x1405, 0x1406, 0x1408, 0x1005)),
                "HCI command routing")
        payload = {0x1403: b"\x23\x01\x64", 0x1405: b"\x23\x01\x00",
                   0x1005: bytes.fromhex("8002 40 0a00 0800")}.get(opcode)
        if payload:
            pair.call("task_wait", 0x2646, message, result=True)
            event = pair.call("buffer_pop", 0x1E2B12A, pool, result=True)
            packet = bytes([14, len(payload)+4, 1]) + opcode.to_bytes(2, "little") + b"\0" + payload
            require(pair.factory.load(event+1, len(packet)) == packet, "Controller reply")
            pair.call("buffer_release", 0x1E2AD56, event)
        else:
            require(not pair.call("buffer_pop", 0x1E2B12A, pool, result=True), "Silent command")
    return pair.results()


def start_controller(elf, app):
    from diff_memory import MemoryPair
    from diff_tasks import TASK_WINDOWS
    from machine import RETURN
    from storage import Storage

    class Controller(Storage):
        def __init__(self, **options):
            super().__init__(seed=False, **options)
            self.start_stacks()

    pair = MemoryPair(elf, app, (*TASK_WINDOWS, (0x4D40, 24), (0xE570, 8),
                                 (0xE57C, 40), (0xE5A8, 516), (DESCRIPTOR, 1024)), Controller)
    pair.call("mailbox_init", 0x279C)
    pair.call("task_launch", 0x1E29986, 0x1DF0000, 0x1E1645E)
    for cpu in pair.both:
        cpu.write(0xE570, "I", 0x1E17BE8)
    factory = pair.factory
    factory.hook(0x1E18098, lambda *_: factory.cpu.set_reg("rets", RETURN))
    factory.call(0x1E18038)
    pair.rebuilt.call("controller_prepare", 0x1DF0002)
    for cpu in pair.both:
        require(cpu.read(0xE578, "I") == (cpu.symbols.get("controller_receive", 0x1E181D8),),
                "HCI callback registration")
    pair.check("HCI queue startup")
    return pair


def compare_controller(elf, app):
    pair = start_controller(elf, app)
    rng = random.Random(0x1E181D8)
    pool, message = 0xE5AC, DESCRIPTOR
    for length in (0, 1, 3, 4, 5, 17, 32, 127, 226, 240, 254):
        packets = []
        for _ in range(20):
            packet = rng.randbytes(length)
            for cpu in pair.both:
                cpu.store(DATA, packet)
                cpu.write(0xE574, "B", 0)
                cpu.write(0xE594+21, "BB", 0, 3)
            pair.call("controller_receive", 0x1E181D8, 1, DATA, length)
            if not pair.factory.read(0xE574, "B")[0]:
                break
            require(pair.factory.read(0xE594+21, "BB") == (1, 0), "Ready HCI worker")
            packets.append(packet)
        require(0 < len(packets) < 20, "HCI queue capacity")
        for packet in packets:
            pair.call("task_wait", 0x2646, message, result=True)
            require(pair.factory.read(message, "I") == (255,), "Controller notification")
            item = pair.call("packet_pop", 0x1E0E8DE, pool, result=True)
            require(pair.factory.read(item, "H") == (length,), "HCI command length")
            require(pair.factory.load(item+2, length) == packet, "HCI command FIFO")
            pair.call("packet_release", 0x1E0E4FE, item)
    return pair.results()


def compare_controller_mail(elf, app):
    from diff_tasks import boot

    pair = boot(elf, app)
    message, link, connection = 0x7200, 0x18000, 0x11424
    pair.windows += ((0x11394, 288),)
    pair.call("controller_post", 0x1E17EEA, 255, 0)  # Task absent.
    pair.call("task_launch", 0x1E29986, 0x1DF0000, 0x1E1645E)

    def consume(*words):
        pair.call("task_wait", 0x2646, message, result=True, budget=15000)
        require(pair.factory.read(message, f"{len(words)}I") == words, "Controller message contents")

    for n in range(16):
        words = tuple(range(40, 40+n))
        pair.call("controller_post", 0x1E17EEA, 0x400002, n, *words, budget=15000)
        consume(0x400002, *words)
        if n < 5:
            pair.call("controller_post_link", 0x1E17F6C, link, n, *words, result=True)
            consume(0x400001, link, *words)
    for cpu in pair.both:
        cpu.write(connection+88, "H", 0x2A)
        cpu.write(connection+116, "I", link)
    pair.call("controller_link_command", 0x1E18246, 0x2B, 2, 0x406, 0x13, result=True)
    pair.call("controller_link_command", 0x1E18246, 0x2A, 2, 0x406, 0x08, result=True)
    consume(0x400003, connection, 0x406, 0x08)
    for reason in (0x13, 0x16, 0xFF):
        pair.call("classic_disconnect", 0x1E20036, 0x2A, reason, result=True)
        consume(0x400003, connection, 0x406, reason)

    # The mailbox holds 512 bytes including the message headers.
    for _ in range(8):
        pair.call("controller_post", 0x1E17EEA, 0x400002, 15, *range(15), budget=15000)
    for active in (0, 1):
        for cpu in pair.both:
            cpu.cpu.set_reg("icfg", 0x300 | active)
        require(pair.call("controller_post_link", 0x1E17F6C, link, 0, result=True) == 21,
                "Controller may not wait on itself")
    pair.call("controller_post", 0x1E17EEA, 255, 0)  # Interrupt cannot wait.
    return pair.results()
