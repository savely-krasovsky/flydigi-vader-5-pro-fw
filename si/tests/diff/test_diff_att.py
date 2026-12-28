"""Compare complete HCI frames from the attribute and LE signaling helpers."""

from random import Random
from struct import pack, unpack_from

from addresses import at
from board import CONTROLLER, Board, controller
from machine import require
from test_diff_kernel import KernelPair

SIGNAL_ID, VALUE = at("runtime", "le_signal_id"), 0x18C00


class Attributes(Board):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.hook(self.symbols["controller_route_acl"], self.route)

    def route(self, data, size, *_):
        self.event("direct", 2, self.load(data, size))


def test_att(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 5924), (VALUE, 256), (SIGNAL_ID, 1)), Attributes)
    rng = Random(0x1E10058)

    def issue(name, *args, signaling=False):
        pair.call(name, *args, budget=12000)
        events = pair.factory.events
        require(events == pair.rebuilt.events,
                f"{name}{args} frames {events} != {pair.rebuilt.events}")
        (route, packet_type, frame), = events
        require(packet_type == 2 and route == ("direct" if signaling else "hci"), name)
        require(unpack_from("<4H", frame) == (handle, len(frame)-4, len(frame)-8,
                                            5 if signaling else channel), f"{name} ACL header")
        return frame[8:]

    for handle, channel in ((0x4a, 4), (0x123, 0x42), (0xfff, 0x1234)):
        state, value = rng.randbytes(5924), rng.randbytes(256)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.write(controller("le_handle"), "H", handle)
            cpu.write(controller("att_channel"), "H", channel)
            cpu.store(VALUE, value)
            cpu.write(controller("host_pending"), "B", 0)
            cpu.write(SIGNAL_ID, "B", handle & 255)
        parameters = issue("le_request_parameters", signaling=True)
        require(parameters == pack("<BB5H", 18, handle & 255, 8, 9, 9, 99, 600), "LE parameters")
        pair.call("le_request_parameters")
        require(not any(cpu.events for cpu in pair.both), "Single outstanding request")
        services = issue("att_services")
        require(services == pack("<BB9H", 17, 6, 1, 7, 0x1800, 8, 11, 0x1801, 12, 16, 0x180a),
                "GAP, GATT and device information groups")
        require(issue("att_write_complete") == b"\x13", "Write acknowledgement")
        require(issue("att_read_zero") == b"\x0b\0", "Single zero octet")
        for start in (0, 1, 11, 12, 15, 17, 23, 133, 256, 0x1234, 0xffff):
            require(issue("att_mtu", start) == bytes([3, start & 255, 0]), "MTU")
            descriptors = (11, 0x2902) if start == 11 else (15, 0x2902, 16, 0x2803)
            require(issue("att_descriptors", start) ==
                    pack("<BB" + "H"*len(descriptors), 5, 1, *descriptors),
                    "Find Information chooses a 14- or 18-byte ACL packet")
            issue("att_serial_characteristic", start)
            require(issue("att_error", start, 8, 10) == pack("<BBHB", 1, 8, start, 10),
                    "Error response")
            require(issue("att_descriptor", start, 0x2902) ==
                    pack("<BBHH", 5, 1, start, 0x2902), "Client configuration")
            require(issue("att_read_word", start) == bytes([11, start >> 8, 0]),
                    "Read high octet and zero")
        for length in range(245):
            require(issue("att_blob", VALUE, length) == b"\x0d"+value[:length],
                    "Long attribute read")
    return pair.results()
