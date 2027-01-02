"""Check LE channel routing and pairing with synthetic identities and storage."""

from itertools import product
from random import Random
from struct import pack, unpack_from

from addresses import at, field, size
from board import CONTROLLER, controller
from machine import require
from records import Records
from test_diff_host_init import put
from test_diff_kernel import KernelPair

PACKET = 0x18C00
SIGNAL_ID = at("runtime", "le_signal_id")
SIGNALING, SECURITY = 5, 6
HISTORY = 104
PEER = size("LePeer")
HISTORY_SIZE = 2 + 10*PEER
PAIR_REQUEST = controller("smp.request")
PAIR_RESPONSE = controller("smp.response")


class LeHost(Records):
    change = None

    def run(self, count):
        if self.change is None:
            return super().run(count)
        steps = super().run(1)
        offset, value, destination, data = self.change
        if self.read(CONTROLLER+offset, "B") == (value,):
            self.store(destination, data)
            self.change = None
        return steps

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.hook("controller_route_acl", self.route)

    def route(self, address, size, *_):
        self.events.append(("acl", self.load(address, size)))


class RoutingHost(LeHost):
    incoming_address = None
    reply_base = None
    history_slot = None
    feature_copies = None
    next_features = None

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if self.feature_copies is not None and dst in (
                self.at(PAIR_REQUEST), self.at(PAIR_RESPONSE)):
            self.feature_copies.append((dst, src, self.load(dst, size)))
            if src == PACKET+8 and self.next_features is not None:
                self.store(PACKET+9, self.next_features)
                self.next_features = None
        return result

    def route(self, address, size, *rest):
        base = address - 1
        require(self.read(base, "B") == (2,), "LE H4 reply type")
        require(self.cpu.get_reg("sp") <= base <= self.call_stack-50 and size+1 <= 50,
                "Short LE response on stack")
        if self.reply_base is None:
            self.reply_base = base
        require(base == self.reply_base, "Common LE signaling and pairing reply area")
        super().route(address, size, *rest)

    def read_record(self, key, dst, size, unused):
        if key == HISTORY:
            self.incoming_address = self.load(controller("remote_address"), 6)
            self.history_slot = dst
            prefix = self.records[key]
            if len(prefix) < size:
                self.events.append(("read", key, size))
                if prefix:
                    self.store(dst, prefix)
                return len(prefix)
        return super().read_record(key, dst, size, unused)

    def write_record(self, key, src, size, unused):
        if key == HISTORY:
            require(src == self.history_slot and size == HISTORY_SIZE, "In-place LE history update")
        return super().write_record(key, src, size, unused)


class LePair(KernelPair):
    def __init__(self, elf, app, model=LeHost):
        super().__init__(elf, app, ((CONTROLLER, 6712), (PACKET, 512), (SIGNAL_ID, 1)), model)
        self.rng = Random(0x1E10C50)

    def prepare(self):
        state = bytearray(self.rng.randbytes(6712))
        put(state, connection_handle=48)
        for cpu in self.both:
            cpu.store(CONTROLLER, state)

    def receive(self, channel, payload, handle=0x50):
        data = pack("<4H", handle, len(payload)+4, len(payload), channel) + payload
        tail = self.rng.randbytes(512 - len(data))
        for cpu in self.both:
            cpu.store(PACKET, data + tail)
        self.call("host_acl", PACKET, len(data), budget=200000)
        require(self.factory.events == self.rebuilt.events,
                f"LE effects on CID {channel}, opcode {payload[0]}")
        require(self.factory.read(controller("le_handle"), "H") == (handle & 0xfff,),
                "Host connection handle")
        return self.factory.events


def check_history_after_att(pair, request, opcode):
    # A full update leaves the record in the ACL workspace. The next
    # read only supplies its header, so the intervening ATT reply must
    # leave every other slot intact. Never seed the stack directly here.
    pair.prepare()
    header = b"\x55\x03"
    history = header + pair.rng.randbytes(HISTORY_SIZE-2)
    for cpu in pair.both:
        cpu.records[HISTORY] = history
    address = b"\x09\x01ABCDEF"
    pair.receive(SECURITY, address)
    previous = pair.factory.records[HISTORY]
    (_, reply), = pair.receive(4, request)
    require(reply[8] == opcode, "Intervening ATT reply")
    for cpu in pair.both:
        cpu.records[HISTORY] = header
    events = pair.receive(SECURITY, address)
    require(events == [("read", HISTORY, HISTORY_SIZE), ("write", HISTORY, previous)],
            "LE history preserved across ATT replies")


def test_history_after_att(elf, app):
    pair = LePair(elf, app, RoutingHost)
    for cpu in pair.both:
        cpu.hook("hci_send_acl", lambda addr, length, *_, c=cpu:
                 c.events.append(("hci", c.load(addr, length))))
    check_history_after_att(pair, pack("<BH", 2, 127), 3)       # Exchange MTU
    check_history_after_att(pair, pack("<BHH", 12, 21, 44), 13)  # Read Blob
    return pair.results()


def check_signaling(pair):
    for handle, identifier, code in product((0x50, 0x2351, 0x4abc, 0xffff), (0, 1, 255),
                                            (0, 18, 19)):
        pair.prepare()
        request = pack("<BB5H", code, identifier, 8, 9, 9, 99, 600)
        events = pair.receive(SIGNALING, request, handle)
        expected = pack("<4HBBHH", handle & 0xfff, 10, 6, 5, 19, identifier, 2, 0)
        require(events == ([("acl", expected)] if code == 18 else []), "LE signaling response")
        if code == 18:
            require(pair.factory.read(SIGNAL_ID, "B") == (identifier,), "Request identifier")

    # Like Classic signaling, the LE handler explicitly supplies its CID.
    # Give the constant template a distinctive channel in the emulator.
    pair.prepare()
    # In the factory the response follows the 15-byte product label.
    templates = ((pair.factory, at("serial_literals", "accept_parameters")),
                 (pair.rebuilt, pair.rebuilt.at("accept_parameters")))
    for cpu, template in templates:
        require(cpu.read(template + 7, "H") == (SIGNALING,), "LE template CID")
        cpu.write(template + 7, "H", 0x1234)
    events = pair.receive(SIGNALING, pack("<BB5H", 18, 3, 8, 9, 9, 99, 600))
    require(events[0][1][6:8] == pack("<H", SIGNALING), "LE signaling CID")
    for cpu, template in templates:
        cpu.write(template + 7, "H", SIGNALING)

    # The identifier and handle have been sampled when the request
    # channel becomes visible. The opcode is still on the wire.
    request = pack("<4HBB5H", 0x2351, 16, 12, SIGNALING, 18, 7, 8, 9, 9, 99, 600)
    response = pack("<4HBBHH", 0x351, 10, 6, SIGNALING, 19, 7, 2, 0)
    for address, data in ((PACKET+9, b"\x33"), (controller("le_handle"), pack("<H", 0x456)),
                          (PACKET+8, b"\x13")):
        pair.prepare()
        for cpu in pair.both:
            cpu.store(PACKET, request)
            cpu.write(controller("le_request"), "H", 0)
            cpu.change = (field("Controller.le_request"), SIGNALING, address, data)
        pair.call("host_acl", PACKET, len(request))
        for cpu in pair.both:
            require(cpu.change is None, "Observed signaling channel")
            expected = [] if address == PACKET+8 else [("acl", response)]
            require(cpu.events == expected, "LE signaling parameter response snapshot")
            if expected:
                require(cpu.read(SIGNAL_ID, "B") == (7,), "Original signaling identifier")


def test_le_acl(elf, app):
    pair = LePair(elf, app, RoutingHost)
    check_signaling(pair)

    # The original seven-byte PDU is published before the peer features
    # are read. The request and the response then go through local copies.
    pair.prepare()
    original = bytes([1, 3, 0, 1, 16, 3, 3])
    replacement = bytes([0, 0, 1, 12, 1, 1])
    for cpu in pair.both:
        cpu.feature_copies = []
        cpu.next_features = replacement
    (_, answer), = pair.receive(SECURITY, original)
    for cpu in pair.both:
        require(cpu.next_features is None and cpu.feature_copies[0][1] == PACKET+8 and
                [(dst, data) for dst, _, data in cpu.feature_copies] == [
                    (cpu.at(PAIR_REQUEST), original),
                    (cpu.at(PAIR_REQUEST), bytes([1])+replacement),
                    (cpu.at(PAIR_RESPONSE), answer[8:])], "SMP request and response snapshots")
        cpu.feature_copies = None

    for address_type, has_key in product((0, 1), (0, 1)):
        pair.prepare()
        for cpu in pair.both:
            cpu.write(controller("peer_address_type"), "B", address_type)
            cpu.write(controller("smp.temporary_key_set"), "B", has_key)
        for code, length in ((1, 6), (3, 16), (4, 16)):
            pdu = bytes([code]) + pair.rng.randbytes(length)
            (_, reply), = pair.receive(SECURITY, pdu)
            require(unpack_from("<4HB", reply) ==
                    (80, length+5, length+1, 6, 2 if code == 1 else code), "Pairing response")
            if code == 1:
                require(reply[9:] == bytes([3, 0, 1, 16, 3, 3]), "Peripheral features")

    for code in (0, 2, 5, 6, 7, 10, 11, 255):
        require(not pair.receive(SECURITY, bytes([code])+pair.rng.randbytes(16)), "Unused SMP PDU")

    for signature, last, match in product((0, 0x55), (0, 1, 8, 9, 255), (False, True)):
        pair.prepare()
        history = bytes([signature, last])+pair.rng.randbytes(10*PEER)
        for cpu in pair.both:
            cpu.records[HISTORY] = history
        address = history[2:8] if match else pair.rng.randbytes(6)
        identity = pair.rng.randbytes(16)
        pair.receive(SECURITY, b"\x08"+identity)
        events = pair.receive(SECURITY, b"\x09\x01"+address)
        require(all(cpu.incoming_address == address for cpu in pair.both),
                "Received address at history read")
        require(events[0] == ("read", HISTORY, HISTORY_SIZE) and
                events[1][:2] == ("write", HISTORY), "LE history transaction")
        index = last+1 if signature == 0x55 and not match and last < 9 else 0
        result = bytearray(history)
        result[:2] = bytes([0x55, index])
        start = 2 + PEER*index
        key = pair.factory.load(controller("local_key"), 16)
        result[start:start+PEER] = address + identity + key
        require(pair.factory.records[HISTORY] == result, "Updated history slot")
        for cpu in pair.both:
            cpu.store(controller("le_peers"), bytes(10*PEER))
        pair.call("profiles_load_peers")
        require(pair.factory.load(controller("le_peers"), 10*PEER) == result[2:],
                "Restore LE history")

    # Observe a changing packet as successive address octets arrive. Then
    # change the shared address when the host publishes the saved cursor.
    # Slot zero still holds the original address in the second case.
    address = b"ABCDEF"
    changed = b"A12345"
    history = b"\x55\x07" + address + bytes(10*PEER-6)
    for offset, value, destination, expected in (
            (field("Controller.remote_address"), ord("A"), PACKET+11, changed),
            (field("Controller.le_peer_slot"), 7, controller("remote_address[1]"), address)):
        pair.prepare()
        for cpu in pair.both:
            cpu.records[HISTORY] = history
            cpu.write(controller("remote_address"), "B", 0)
            cpu.write(controller("le_peer_slot"), "B", 0)
            cpu.change = (offset, value, destination, changed[1:])
        pair.receive(SECURITY, b"\x09\x01" + address)
        for cpu in pair.both:
            require(cpu.change is None, "LE history publication")
            require(cpu.incoming_address == expected,
                    "Address snapshot before comparing slot zero")
            require(cpu.records[HISTORY][1] == 8 and
                    cpu.read(controller("le_peer_slot"), "B") == (8,), "Next LE history slot")
            start = 2 + 8*PEER
            require(cpu.records[HISTORY][start:start+6] == changed, "LE address at history write")
    # When storage returns only a prefix, the unused slots and any
    # missing header bytes come from the local buffer that it read into.
    for length in (0, 1, 2, 3, 2+PEER, 2+7*PEER, HISTORY_SIZE-1):
        pair.prepare()
        identity = pair.rng.randbytes(16)
        pair.receive(SECURITY, b"\x08" + identity)
        prefix = (b"\x55\x03" + pair.rng.randbytes(HISTORY_SIZE-2))[:length]
        prior = b"\x55\x07" + pair.rng.randbytes(HISTORY_SIZE-2)
        for cpu in pair.both:
            cpu.store(cpu.history_slot, prior)
            cpu.records[HISTORY] = prefix
        result = bytearray(prefix + prior[length:])
        slot = result[1] + 1
        result[1] = slot
        start = 2 + PEER*slot
        key = pair.factory.load(controller("local_key"), 16)
        result[start:start+PEER] = address + identity + key
        events = pair.receive(SECURITY, b"\x09\x01" + address)
        require(events == [("read", HISTORY, HISTORY_SIZE), ("write", HISTORY, result)],
                f"LE history after a {length}-byte read")
    return pair.results()
