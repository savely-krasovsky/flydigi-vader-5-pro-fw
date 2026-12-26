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
