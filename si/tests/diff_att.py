"""Compare complete HCI frames from the attribute and LE signaling helpers."""

from random import Random
from struct import pack, unpack_from

from board import Board, CONTROLLER
from diff_kernel import KernelPair
from machine import require

SIGNAL_ID, VALUE = 0x2962, 0x18C00


class Attributes(Board):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.hook(self.symbols.get("controller_route_acl", 0x1E184DC), self.route)

    def route(self, data, size, *_):
        self.event("direct", 2, self.load(data, size))


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 5924), (VALUE, 256), (SIGNAL_ID, 1)), Attributes)
    rng = Random(0x1E10058)

    def issue(name, address, *args, signaling=False):
        pair.call(name, address, *args, budget=12000)
        events = pair.factory.events
        require(events == pair.rebuilt.events, f"{name}{args} frames {events} != {pair.rebuilt.events}")
        (route, packet_type, frame), = events
        require(packet_type == 2 and route == ("direct" if signaling else "hci"), name)
        require(unpack_from("<4H", frame) == (handle, len(frame)-4, len(frame)-8,
                                            5 if signaling else channel), f"{name} ACL header")
        return frame[8:]

    for handle, channel in ((0x4a, 4), (0x123, 0x42), (0xfff, 0x1234)):
        state, value = rng.randbytes(5924), rng.randbytes(256)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(CONTROLLER+194, "H", handle)
            cpu.write(CONTROLLER+204, "H", channel)
            cpu.store(VALUE, value)
            cpu.write(CONTROLLER+460, "B", 0)
            cpu.write(SIGNAL_ID, "B", handle & 255)
        parameters = issue("le_request_parameters", 0x1E100FA, signaling=True)
        require(parameters == pack("<BB5H", 18, handle & 255, 8, 9, 9, 99, 600), "LE parameters")
        pair.call("le_request_parameters", 0x1E100FA)
        require(not any(cpu.events for cpu in pair.both), "Single outstanding request")
        services = issue("att_services", 0x1E100AE)
        require(services == pack("<BB9H", 17, 6, 1, 7, 0x1800, 8, 11, 0x1801, 12, 16, 0x180a),
                "GAP, GATT and device information groups")
        require(issue("att_write_complete", 0x1E10360) == b"\x13", "Write acknowledgement")
        require(issue("att_read_zero", 0x1E1072E) == b"\x0b\0", "Single zero octet")
        for start in (0, 1, 11, 12, 15, 17, 23, 133, 256, 0x1234, 0xffff):
            require(issue("att_mtu", 0x1E10058, start) == bytes([3, start & 255, 0]), "MTU")
            descriptors = (11, 0x2902) if start == 11 else (15, 0x2902, 16, 0x2803)
            require(issue("att_descriptors", 0x1E10284, start) ==
                    pack("<BB" + "H"*len(descriptors), 5, 1, *descriptors),
                    "Find Information chooses a 14- or 18-byte ACL packet")
            issue("att_serial_characteristic", 0x1E101C2, start)
            require(issue("att_error", 0x1E10164, start, 8, 10) == pack("<BBHB", 1, 8, start, 10),
                    "Error response")
            require(issue("att_descriptor", 0x1E102FA, start, 0x2902) ==
                    pack("<BBHH", 5, 1, start, 0x2902), "Client configuration")
            require(issue("att_read_word", 0x1E106D2, start) == bytes([11, start >> 8, 0]),
                    "Read high octet and zero")
        for length in range(245):
            require(issue("att_blob", 0x1E1077A, VALUE, length) == b"\x0d"+value[:length],
                    "Long attribute read")
    return pair.results()
