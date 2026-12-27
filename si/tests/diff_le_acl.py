"""Check LE channel routing and pairing with synthetic identities and storage."""

from itertools import product
from random import Random
from struct import pack, unpack_from

from board import CONTROLLER
from diff_kernel import KernelPair
from machine import require
from records import Records

PACKET = 0x18C00
HOST_ACL = 0x1E10B7E
ACL_FRAME = 52 + 872  # saved registers and local storage
SIGNAL_ID = 0x2962
SIGNALING, SECURITY = 5, 6
HISTORY = 104
PEER = 38
HISTORY_SIZE = 2 + 10*PEER
PAIR_REQUEST = CONTROLLER+5782
PAIR_RESPONSE = PAIR_REQUEST+7


class LeHost(Records):
    change = None

    def run(self, count):
        if self.change is None:
            return super().run(count)
        steps = super().run(1)
        field, value, destination, data = self.change
        if self.read(CONTROLLER+field, "B") == (value,):
            self.store(destination, data)
            self.change = None
        return steps

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.hook(self.symbols.get("controller_route_acl", 0x1E184DC), self.route)

    def route(self, address, size, *_):
        self.events.append(("acl", self.load(address, size)))


class RoutingHost(LeHost):
    ordered_windows = ((CONTROLLER, 6712), (PACKET, 512))
    incoming_address = None
    reply_base = None
    history_slot = None
    feature_copies = None
    next_features = None

    def copy(self, dst, src, size, unused):
        result = super().copy(dst, src, size, unused)
        if self.feature_copies is not None and dst in (PAIR_REQUEST, PAIR_RESPONSE):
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
            self.incoming_address = self.load(CONTROLLER+638, 6)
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
        state[88] = 48
        for cpu in self.both:
            cpu.store(CONTROLLER, state)

    def receive(self, channel, payload, handle=0x50):
        data = pack("<4H", handle, len(payload)+4, len(payload), channel) + payload
        tail = self.rng.randbytes(512 - len(data))
        for cpu in self.both:
            cpu.store(PACKET, data + tail)
        self.call("host_acl", HOST_ACL, PACKET, len(data), budget=200000)
        require(self.factory.events == self.rebuilt.events, f"LE effects on CID {channel}, opcode {payload[0]}")
        require(self.factory.read(CONTROLLER+194, "H") == (handle & 0xfff,), "Host connection handle")
        return self.factory.events


def compare(elf, app):
    pair = LePair(elf, app, RoutingHost)
    for handle, identifier, code in product((0x50, 0x2351, 0x4abc, 0xffff), (0, 1, 255), (0, 18, 19)):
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
    for cpu in pair.both:
        template = cpu.symbols.get("serial_literals", 0x1E14A33) + 15
        cpu.write(template+7, "H", 0x1234)
    events = pair.receive(SIGNALING, pack("<BB5H", 18, 3, 8, 9, 9, 99, 600))
    require(events[0][1][6:8] == pack("<H", SIGNALING), "LE signaling CID")
    for cpu in pair.both:
        template = cpu.symbols.get("serial_literals", 0x1E14A33) + 15
        cpu.write(template+7, "H", SIGNALING)
    require(pair.factory.reply_base == pair.factory.call_stack-ACL_FRAME+10, "SI primary reply area")

    # The identifier and handle have been sampled when the request
    # channel becomes visible. The opcode is still on the wire.
    request = pack("<4HBB5H", 0x2351, 16, 12, SIGNALING, 18, 7, 8, 9, 9, 99, 600)
    response = pack("<4HBBHH", 0x351, 10, 6, SIGNALING, 19, 7, 2, 0)
    for address, data in ((PACKET+9, b"\x33"), (CONTROLLER+194, pack("<H", 0x456)),
                          (PACKET+8, b"\x13")):
        pair.prepare()
        for cpu in pair.both:
            cpu.store(PACKET, request)
            cpu.write(CONTROLLER+210, "H", 0)
            cpu.change = (210, SIGNALING, address, data)
        pair.call("host_acl", HOST_ACL, PACKET, len(request))
        for cpu in pair.both:
            require(cpu.change is None, "Observed signaling channel")
            expected = [] if address == PACKET+8 else [("acl", response)]
            require(cpu.events == expected, "LE signaling parameter response snapshot")
            if expected:
                require(cpu.read(SIGNAL_ID, "B") == (7,), "Original signaling identifier")

    # The original seven-byte PDU is published before the peer features
    # are read. Request and response then share a seven-byte stack slot.
    pair.prepare()
    original = bytes([1, 3, 0, 1, 16, 3, 3])
    replacement = bytes([0, 0, 1, 12, 1, 1])
    for cpu in pair.both:
        cpu.feature_copies = []
        cpu.next_features = replacement
    (_, answer), = pair.receive(SECURITY, original)
    for cpu in pair.both:
        # The factory primary buffer starts three bytes into the frame.
        # The current C buffer owns three extra declaration bytes, so its
        # staging slot starts earlier. Both touch the same seven bytes
        # immediately before their short response.
        slot = cpu.reply_base - len(original)
        require(cpu.call_stack-ACL_FRAME <= slot, "SMP staging within the ACL frame")
        require(cpu.next_features is None and cpu.feature_copies == [
            (PAIR_REQUEST, PACKET+8, original),
            (PAIR_REQUEST, slot, bytes([1])+replacement),
            (PAIR_RESPONSE, slot, answer[8:]),
        ], "SMP request and response snapshots")
        cpu.feature_copies = None

    for address_type, has_key in product((0, 1), (0, 1)):
        pair.prepare()
        for cpu in pair.both:
            cpu.write(CONTROLLER+95, "B", address_type)
            cpu.write(CONTROLLER+5809, "B", has_key)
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
        require(events[0] == ("read", HISTORY, HISTORY_SIZE) and events[1][:2] == ("write", HISTORY),
                "LE history transaction")
        index = last+1 if signature == 0x55 and not match and last < 9 else 0
        result = bytearray(history)
        result[:2] = bytes([0x55, index])
        start = 2 + PEER*index
        result[start:start+PEER] = address + identity + pair.factory.load(CONTROLLER+5890, 16)
        require(pair.factory.records[HISTORY] == result, "Updated history slot")
        for cpu in pair.both:
            cpu.store(CONTROLLER+5368, bytes(380))
        pair.call("profiles_load_peers", 0x1E02F5E)
        require(pair.factory.load(CONTROLLER+5368, 380) == result[2:], "Restore LE history")

    # Observe a changing packet as successive address octets arrive. Then
    # change the shared address when the host publishes the saved cursor.
    # Slot zero still holds the original address in the second case.
    address = b"ABCDEF"
    changed = b"A12345"
    history = b"\x55\x07" + address + bytes(10*PEER-6)
    for field, value, destination in ((638, ord("A"), PACKET+11), (86, 7, CONTROLLER+639)):
        pair.prepare()
        for cpu in pair.both:
            cpu.records[HISTORY] = history
            cpu.write(CONTROLLER+638, "B", 0)
            cpu.write(CONTROLLER+86, "B", 0)
            cpu.change = (field, value, destination, changed[1:])
        pair.receive(SECURITY, b"\x09\x01" + address)
        for cpu in pair.both:
            require(cpu.change is None, "LE history publication")
            require(cpu.incoming_address == (changed if field == 638 else address),
                    "Address snapshot before comparing slot zero")
            require(cpu.records[HISTORY][1] == 8 and cpu.read(CONTROLLER+86, "B") == (8,),
                    "Next LE history slot")
            start = 2 + 8*PEER
            require(cpu.records[HISTORY][start:start+6] == changed, "LE address at history write")
    # The identity handler uses a different stack frame from startup.
    # When storage returns only a prefix, the unused slots and any
    # missing header bytes come from that same local buffer.
    require(all(cpu.history_slot == cpu.call_stack-ACL_FRAME+78 for cpu in pair.both),
            "ACL history slot after saved registers and H4 buffers")
    for length in (0, 1, 2, 3, 2+PEER, 2+7*PEER, HISTORY_SIZE-1):
        pair.prepare()
        identity = pair.rng.randbytes(16)
        pair.receive(SECURITY, b"\x08" + identity)
        prefix = (b"\x55\x03" + pair.rng.randbytes(HISTORY_SIZE-2))[:length]
        prior = b"\x55\x07" + pair.rng.randbytes(HISTORY_SIZE-2)
        for cpu in pair.both:
            require(cpu.reply_base + 50 <= cpu.history_slot, "Separate H4 and history buffers")
            cpu.store(cpu.call_stack-ACL_FRAME+78, prior)
            cpu.records[HISTORY] = prefix
        result = bytearray(prefix + prior[length:])
        slot = result[1] + 1
        result[1] = slot
        start = 2 + PEER*slot
        result[start:start+PEER] = address + identity + pair.factory.load(CONTROLLER+5890, 16)
        events = pair.receive(SECURITY, b"\x09\x01" + address)
        require(events == [("read", HISTORY, HISTORY_SIZE), ("write", HISTORY, result)],
                f"LE history after a {length}-byte read")
    return pair.results()
