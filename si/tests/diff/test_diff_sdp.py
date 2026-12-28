"""Reassemble the five SDP query variants for both Bluetooth HID modes."""

from struct import pack, unpack_from

from addresses import at
from board import CONTROLLER, Board, controller
from machine import require
from test_diff_hid import report_widths
from test_diff_kernel import KernelPair

ALL, PNP, HID = 1, 0x12, 0x2411
ATTRIBUTE, SEARCH = 5, 7
REPLY = 0x18E00


class SdpBoard(Board):
    watch_header = False
    watch_payload = False

    def run(self, count):
        if self.watch_payload:
            ran = super().run(1)
            # Once the receiver sees the first two payload octets, change
            # both source fields. The in-flight fragment keeps its input.
            if b"\xde\xc0" in self.load(self.call_stack-160, 160):
                self.write(controller("sdp.offset"), "H", 16)
                self.write(controller("sdp_record"), "I", REPLY+512)
                self.watch_payload = False
            return ran
        if not self.watch_header:
            return super().run(count)
        ran = super().run(1)
        # Change the source after each field is committed. A second load
        # of either the phase or the continuation word changes the reply.
        if self.read(REPLY+15, "B") == (64,):
            self.write(controller("sdp_phase"), "B", 255)
        if self.read(REPLY+81, "B") == (0x12,):
            self.write(controller("sdp.next"), "H", 0xABCD)
            self.watch_header = False
        return ran


def decode(data, offset=0):
    """Read one SDP data element, respecting each enclosing sequence length."""
    tag = data[offset]
    offset += 1
    kind, size = divmod(tag, 8)
    if size <= 4:
        length = 1 << size
    else:
        width = 1 << (size-5)
        length = int.from_bytes(data[offset:offset+width], "big")
        offset += width
    end = offset + length
    require(end <= len(data), "SDP element exceeds record")
    if kind == 6:
        children = []
        while offset < end:
            item, offset = decode(data, offset)
            children.append(item)
        require(offset == end, "SDP child exceeds sequence")
        return children, end
    if kind == 4:
        return data[offset:end], end
    require(kind in (1, 3, 5), "Unexpected SDP type")
    return int.from_bytes(data[offset:end], "big"), end


def attributes(items):
    return dict(zip(items[::2], items[1::2], strict=True))


def check_records(mode, data):
    records, end = decode(data)
    require(end == len(data) and len(records) == 2, "HID and PnP records")
    hid, pnp = map(attributes, records)
    require(hid[0] == 0x10000 and hid[1] == [0x1124] and pnp[1] == [0x1200], "Service classes")
    require(hid[4] == [[0x100, 17], [17]] and hid[13] == [[[0x100, 19], [17]]], "HID channels")
    (kind, descriptor), = hid[0x206]
    require(kind == 0x22, "HID report descriptor")
    if mode == 18:
        identity = 0x057E, 0x2009
        expected = {("in", 0x21): 384, ("in", 0x30): 384, ("in", 0x3f): 88}
        expected.update({("in", i): 361*8 for i in (0x31, 0x32, 0x33)})
        expected.update({("out", i): 384 for i in (1, 0x10, 0x11, 0x12)})
    else:
        identity = 0x045E, 0x02E0
        expected = {("in", 1): 120, ("in", 2): 8, ("out", 3): 64, ("in", 4): 8}
    require((pnp[0x201], pnp[0x202]) == identity, "PnP identity")
    require(report_widths(descriptor) == expected, "Wireless HID report widths")
    return records


class SdpPair(KernelPair):
    """Validate each relocated Classic record before translating its pointers."""

    records = at("sdp_services")
    pointer = controller("sdp_record")

    def __init__(self, elf, app, windows, model):
        super().__init__(elf, app, windows, model)
        if self.relocated:
            self.base = self.rebuilt.at(self.records)
            self.size = 0
            for mode, length in ((18, 528), (19, 706)):
                source = self.factory.load(self.records+self.size, length)
                target = self.rebuilt.load(self.base+self.size, length)
                require(source == target, f"Relocated SDP records for mode {mode}")
                check_records(mode, source)
                self.size += length

    def check_record(self, original, current):
        offset = original - self.records
        expected = self.base + offset if 0 <= offset < self.size else original
        require(current == expected, f"SDP record pointer {current:#x} != {expected:#x}")

    def snapshot(self, cpu, start, size):
        data = super().snapshot(cpu, start, size)
        offset = cpu.at(self.pointer) - start
        if self.relocated and cpu is self.rebuilt and 0 <= offset <= size-4:
            original, = self.factory.read(self.pointer, "I")
            self.check_record(original, unpack_from("<I", data, offset)[0])
            data = data[:offset] + pack("<I", original) + data[offset+4:]
        return data

    def check(self, name):
        if self.relocated and self.factory.ram_order is not None:
            # Compare every access to the pointer, including intermediate
            # values. Keep the original address, width and order checks.
            events = self.rebuilt.ram_order.events
            for index, (a, b) in enumerate(zip(self.factory.ram_order.events, events)):
                if a[1:3] == (self.pointer, 4) and a[:3] == b[:3]:
                    self.check_record(a[3], b[3])
                    events[index] = a
        super().check(name)


def test_sdp(elf, app):
    pair = SdpPair(elf, app, ((CONTROLLER, 5924), (REPLY-4, 108)), SdpBoard)

    for response in (ATTRIBUTE, SEARCH):
        for phase, count in ((1, 64), (2, 64), (255, 1), (255, 63), (255, 64)):
            tail = b"\0" if phase == 255 else b"\x02\x12\x34"
            length = 11 + count + len(tail)
            for cpu in pair.both:
                cpu.store(REPLY-4, b"\xa5"*108)
                cpu.write(controller("connection_handle"), "B", 0x33)
                cpu.write(controller("sdp_phase"), "B", phase)
                cpu.write(controller("channels.remote_sdp"), "H", 0x4567)
                cpu.store(controller("sdp"), b"\xca\xfe")
                cpu.write(controller("sdp.next"), "H", 0x1234)
                cpu.watch_header = phase != 255
            pair.call("sdp_header", REPLY, length, response)
            header = pack("<B4HB", 2, 0x2033, length, length-4, 0x4567, response)
            header += pack(">HHH", 0xCAFE, length-9, count)
            expected = header + b"\xa5"*count + tail
            require(pair.factory.load(REPLY, 100) == expected.ljust(100, b"\xa5"), "SDP header")
            require(all(not cpu.watch_header for cpu in pair.both), "Continuation offset written")

    # Service boundaries are fixed in the host. Change the encoded
    # inner HID length in the emulator and check the transfer size.
    for mode, base, size in ((18, 0, 382), (19, 528, 570)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "BxB", mode, 0)
            cpu.store(at("sdp_services")+base+4, pack(">H", size-4))
        pair.call("sdp_attributes", HID, ATTRIBUTE)
        require(pair.factory.events == pair.rebuilt.events, "HID record first fragment")
        require(pair.factory.read(controller("sdp.length"), "H") == (size-3,),
                "Fixed HID record length")
        for cpu in pair.both:
            cpu.store(at("sdp_services")+base+4, pack(">H", size-3))

    for length in (95, 160):
        record = bytearray(range(192))
        record[64:66] = b"\xde\xc0"
        for cpu in pair.both:
            cpu.store(cpu.call_stack-160, bytes(160))
            cpu.write(controller("sdp_phase"), "B", 1)
            cpu.write(controller("sdp.next"), "HHH", 64, 0, length)
            cpu.write(controller("sdp_record"), "I", REPLY+256)
            cpu.store(REPLY+256, record)
            cpu.store(REPLY+512, b"\xee"*192)
            cpu.watch_payload = True
        pair.call("sdp_attributes", HID, ATTRIBUTE)
        require(all(not cpu.watch_payload for cpu in pair.both), "Fragment copy observed")
        require(pair.factory.events == pair.rebuilt.events, "Stable SDP source")
        (_, _, packet), = pair.factory.events
        count = min(length+3-64, 64)
        require(packet[15:15+count] == record[64:64+count], "Fragment from original record")

    def query(mode, service, response):
        for cpu in pair.both:
            cpu.write(controller("connection_handle"), "B", 0x33)
            cpu.write(controller("mode"), "BxB", mode, 0)
            cpu.write(controller("channels.remote_sdp"), "H", 0x1234)
            cpu.write(controller("acl_sent"), "I", 0)
        result = bytearray()
        for index in range(12):
            transaction = pack(">H", 0xcafe + index)
            for cpu in pair.both:
                cpu.store(controller("sdp"), transaction)
            # A single Switch HID search has a one-octet tail. Stop
            # before that copy and check the six complete responses.
            if (mode, service, response, index) == (18, HID, SEARCH, 6):
                return bytes(result)
            pair.call("sdp_attributes", service, response)
            require(pair.factory.events == pair.rebuilt.events, "SDP fragment")
            (kind, protocol, packet), = pair.factory.events
            require((kind, protocol) == ("hci", 2), "Expected HCI ACL packet")
            require(unpack_from("<4H", packet) == (0x2033, len(packet)-4, len(packet)-8, 0x1234),
                    "SDP ACL and L2CAP sizes")
            require(packet[8] == response and packet[9:11] == transaction, "SDP transaction")
            params, count = unpack_from(">HH", packet, 11)
            require(params == len(packet)-13 and 0 < count <= 64, "SDP parameter length")
            result.extend(packet[15:15+count])
            state = packet[15+count:]
            require(pair.factory.read(controller("acl_sent"), "I") == (index+1,), "ACL credits")
            if state == b"\0":
                require(pair.factory.read(controller("sdp_phase"), "B") == (255,), "Final response")
                break
            require(count == 64 and state == pack(">BH", 2, len(result)), "SDP continuation")
        else:
            raise AssertionError("SDP did not complete")
        return bytes(result)

    for mode in (18, 19):
        data = query(mode, ALL, SEARCH)
        records = check_records(mode, data)
        complete = data
        for service, expected in zip((HID, PNP), records, strict=True):
            for response in (ATTRIBUTE, SEARCH):
                data = query(mode, service, response)
                if (mode, service, response) == (18, HID, SEARCH):
                    require(data == b"\x36\x01\x7e" + complete[3:384], "Switch search prefix")
                    continue
                record, end = decode(data)
                require(end == len(data) and record ==
                        ([expected] if response == SEARCH else expected),
                        "Single service differs from combined response")
    return pair.results()
