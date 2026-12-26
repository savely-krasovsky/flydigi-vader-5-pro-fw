"""Query the factory and reconstructed GATT profiles over identical ACL frames."""

from itertools import product
from struct import pack, unpack_from

from board import CONTROLLER, HCI_SEND
from diff_le_acl import LeHost, LePair
from machine import require


class Server(LeHost):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.write(0xE578, "I", HCI_SEND)
        self.hook(HCI_SEND, self.transmit)
        self.hook(self.symbols.get("task_delay", 0x1908),
                  lambda ticks, *_: self.events.append(("delay", ticks)))

    def transmit(self, kind, address, size, _):
        require(kind == 2 and size <= 256, "GATT HCI ACL")
        self.events.append(("hci", self.load(address, size)))


def compare(elf, app):
    pair = LePair(elf, app, Server)
    pair.prepare()

    def query(opcode, start, end, *words):
        request = pack("<B" + "H"*(2+len(words)), opcode, start, end, *words)
        try:
            effects = pair.receive(4, request, 0x2350)
        except AssertionError as error:
            raise AssertionError(f"Profile {profile} request {request.hex()} {error}") from error
        if not effects:
            return None
        kind, frame = effects[0]
        require(kind == "hci" and unpack_from("<4H", frame) == (0x350, len(frame)-4, len(frame)-8, 4),
                "Attribute response transport")
        return frame[8:]

    for profile in (0, 1, 4):
        for cpu in pair.both:
            cpu.write(CONTROLLER+1326, "B", profile)
            cpu.write(CONTROLLER+460, "B", 0)
        require(query(2, 127, 0) == bytes([3, 133 if profile == 4 else 23, 0]), "Advertised MTU")
        require(query(8, 1, 65535, 0x2a00) == b"\x09\x15\x03\0Flydigi Vader 5 Pro", "GAP name")
        for start in range(1, 54):
            for end in (*range(start, 54), 65535):
                query(4, start, end)
                query(8, start, end, 0x2803)
            for end, type_id in product((40, 65535), (0x2802, 0x2a00, 0x2a50, 0x2b3a, 0x2a20)):
                query(8, start, end, type_id)
            for type_id in (0x2800, 0x2801, 0x2803):
                query(16, start, 65535, type_id)
        for start, end, uuid in product((1, 8, 12, 50), (10, 65535), (0x1800, 0x1801, 0x180a)):
            query(6, start, end, 0x2800, uuid)
            query(6, start, end, 0x2801, uuid)
        for start, end in ((1, 7), (1, 11), (8, 11), (22, 40), (42, 46)):
            query(16, start, end, 0x2800)
    return pair.results()
