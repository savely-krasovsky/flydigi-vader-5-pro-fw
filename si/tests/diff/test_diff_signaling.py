"""Exercise Classic channel state and inspect all HCI packets after each PDU."""

from itertools import product
from random import Random
from struct import pack, pack_into

from addresses import at, field
from board import CONTROLLER, Board, controller
from machine import require
from test_diff_host_init import put
from test_diff_le_acl import ACL_FRAME, PACKET
from test_diff_sdp import SdpPair

SDP, CONTROL, INTERRUPT = 1, 17, 19
REMOTE = {SDP: field("Controller.channels.remote_sdp"),
          CONTROL: field("Controller.channels.remote_control"),
          INTERRUPT: field("Controller.channels.remote_interrupt")}
LOCAL = {SDP: field("Controller.channels.local_sdp"),
         CONTROL: field("Controller.channels.local_control"),
         INTERRUPT: field("Controller.channels.local_interrupt")}
ARGUMENT, SOURCE = field("Controller.channel_argument"), field("Controller.source_channel")


class ClassicHost(Board):
    ordered_windows = ((CONTROLLER, 6712), (PACKET, 256))
    response_buffers = None
    handoff = None
    replacement = None

    def run(self, count):
        if self.replacement is None:
            return super().run(count)
        steps = super().run(1)
        offset, value, address, data = self.replacement
        if self.read(CONTROLLER+offset, "B") == (value,):
            self.store(address, data)
            self.replacement = None
        return steps

    def hci_send(self, kind, address, size, unused):
        if self.response_buffers is not None and kind == 2:
            require(self.cpu.get_reg("sp") <= address-1 and address+size <= self.call_stack,
                    "Stack ACL reply")
            require(self.read(address-1, "B") == (2,), "Classic H4 reply type")
            self.response_buffers.append((address-1, size+1))
        super().hci_send(kind, address, size, unused)
        if self.handoff is not None:
            expected, target, channel = self.handoff
            require(kind == expected, "Channel handoff packet type")
            self.write(target, "H", channel)
            self.handoff = None

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.hook("usb_disable", lambda *_: self.event("detach"))


class ClassicPair(SdpPair):
    def __init__(self, elf, app, model=ClassicHost):
        super().__init__(elf, app, ((CONTROLLER, 6712), (PACKET, 256)), model)
        self.rng = Random(0x1E10B7E)

    def prepare(self, service=CONTROL, incoming=0, mode=18, flags=0):
        state = bytearray(self.rng.randbytes(6712))
        put(state, connection_handle=0x30, signal_id=255, mode=mode, channel_service=service,
            incoming_link=incoming, control_ready=0, flags=flags,
            channels=pack("<7H", 66, 64, 0x1250, 0x1251, 0x1252, 65, 66))
        for cpu in self.both:
            cpu.store(CONTROLLER, state)

    def replace_after(self, offset, value, address, data):
        """Change the input as soon as the receiver publishes the byte at this
        offset of the Controller."""
        for cpu in self.both:
            cpu.write(CONTROLLER+offset, "B", value ^ 0xff)
            cpu.replacement = offset, value, address, data

    def execute(self, name, *args):
        self.call(name, *args, budget=50000)
        require(all(cpu.replacement is None for cpu in self.both), "Classic field was published")
        expected = self.factory.events
        require(self.rebuilt.events == expected,
                f"{name}{args} effects {expected} != {self.rebuilt.events}")
        return expected

    def receive(self, name, channel, payload):
        data = pack("<4H", 0x2030, len(payload)+4, len(payload), channel) + payload
        tail = self.rng.randbytes(256 - len(data))
        for cpu in self.both:
            cpu.store(PACKET, data + tail)
        return self.execute(name, PACKET, len(data))

    def signal(self, code, target, source=0, result=0, size=8):
        pdu = pack("<BBHHHHH", code, 13, size, target, source, result, 0)
        return self.receive("host_acl", 1, pdu)


def check_reply_buffers(pair):
    """Short SDP, Classic signaling and ATT declarations share one slot."""
    pair.prepare()
    for cpu in pair.both:
        cpu.response_buffers = []
        # Distinguish the assigned CID from the value in the H4 template.
        cpu.write(at("feature_response")+7, "H", 0x1234)
    events = pair.signal(10, 2)
    require(events[0][2][6:8] == pack("<H", 1), "Classic signaling CID")
    for cpu in pair.both:
        cpu.write(at("feature_response")+7, "H", 1)
    pair.signal(10, 3)
    pair.signal(4, 65)
    pair.signal(6, 65, 0x2222)

    for service in (1, 0x12, 0x2411, 0x1201):
        pdu = bytearray(17)
        pack_into(">BHH", pdu, 0, 2, 0x42, 12)
        pack_into("<H", pdu, 8, service)
        pair.receive("host_acl", 64, pdu)
    pdu[0] = 6
    pair.receive("host_acl", 64, pdu)

    # Connection setup sends a response and calls channels_configure,
    # whose separate frame holds a second outgoing packet.
    pair.signal(2, CONTROL, 0x1001)
    for cpu in pair.both:
        cpu.write(controller("connection_handle"), "B", 0x31)
        cpu.write(controller("flashplay.pair"), "B", 1)
    pair.receive("host_acl", 4, pack("<BHHH", 8, 12, 16, 0x2803))
    for cpu in pair.both:
        addresses, lengths = zip(*cpu.response_buffers)
        require(lengths == (21, 25, 23, 17, 27, 23, 23, 19, 20, 21, 21, 25),
                "Classic and ATT H4 template sizes")
        require(len(set(addresses[:-2] + addresses[-1:])) == 1 and addresses[-2] != addresses[0],
                "Shared ACL responses and separate configuration request")
        require(addresses[0] == cpu.call_stack-ACL_FRAME+460, "SI secondary reply area")
        cpu.response_buffers = None


def test_signaling(elf, app):
    pair = ClassicPair(elf, app)
    check_reply_buffers(pair)
    for service in (*range(24), 255):
        pair.prepare()
        events = pair.execute("channels_configure", service)
        channel = {1: 0x1250, 3: 0, 17: 0x1251, 19: 0x1252}.get(service, 64)
        expected = pack("<4HBB3HBBH", 0x2030, 16, 12, 1, 4, 0, 8, channel, 0, 1, 2, 800)
        require(events == [("hci", 2, expected)], "Configure with MTU and wrapped identifier")
    # A distinct channel in the emulator distinguishes a table lookup
    # from clearing the two bytes or keeping the template value of 64.
    pair.prepare()
    for cpu in pair.both:
        require(cpu.read(at("rfcomm_channel"), "H") == (0,), "Factory RFCOMM channel")
        cpu.write(at("rfcomm_channel"), "H", 0x6996)
    events = pair.execute("channels_configure", 3)
    require(events[0][2][12:14] == bytes((0x96, 0x69)), "RFCOMM configuration constant")
    pair.prepare(3)
    events = pair.signal(2, 3, 0x1456)
    require(events[0][2][14:16] == bytes((0x96, 0x69)), "RFCOMM connection constant")
    # Configuration replies select a remote CID by the request's local
    # CID. The last allocated channel (67) has no HID binding.
    for local, remote in ((65, 0x1251), (66, 0x1252), (67, 0x1250)):
        reply = pair.signal(4, local)[0][2]
        require(reply[12:14] == pack("<H", remote), "Configuration by local CID")

    # Reconnect HID control on the last allocated CID while its old
    # interrupt binding still exists. Only control claims the response.
    pair.prepare(CONTROL)
    pair.signal(3, 0x1251)
    require(pair.factory.read(controller("channels.local_control"), "HH") == (66, 66),
            "Reused HID CID")
    require(pair.signal(4, 66)[0][2][12:14] == pack("<H", 0x1251), "Control CID takes priority")
    require(pair.signal(4, 65)[0][2][12:14] == pack("<H", 0x1250), "Previous CID falls back to SDP")
    for cpu in pair.both:
        cpu.write(at("rfcomm_channel"), "H", 0)

    for result in (0, 1, 2, 4, 255):
        events = pair.execute("hid_handshake", result)
        expected = pack("<4HB", 0x2030, 5, 1, 0x1251, result)
        require(events == [("hci", 2, expected)], "Control handshake")

    for service, incoming, last in product((SDP, CONTROL, INTERRUPT, 3, 0, 2), (0, 1),
                                           (63, 255, 65535)):
        pair.prepare(service, incoming)
        for cpu in pair.both:
            cpu.write(controller("channels"), "H", last)
        pair.signal(2, service, 0x1456)
        for result in (0, 1, 2, 0x100):
            pair.prepare(service, incoming, flags=1 << 20)
            pair.signal(3, 0x1457, result=result)
    for target in (64, 65, 66, 0x1234):
        pair.prepare()
        pair.signal(4, target)
        for incoming, ready, dirty, flags in product((0, 1), (0, 1, 2), (0, 1, 2), (0, 0x8080)):
            pair.prepare(CONTROL, incoming, flags=flags)
            for cpu in pair.both:
                cpu.write(controller("control_ready"), "B", ready)
                cpu.write(controller("profile_dirty"), "B", dirty)
            pair.signal(5, target)
    for remote, incoming, state, flags in product(
            (0x1250, 0x1251, 0x1252), (0, 1), (0, 1), (0, 128, 1 << 19)):
        pair.prepare(CONTROL, incoming, flags=flags)
        for cpu in pair.both:
            cpu.write(controller("link_state"), "B", state)
        pair.signal(6, 65, remote)
    for size, info in product((0, 1, 2, 3), (1, 2, 3, 4, 0x102)):
        pair.prepare()
        pair.signal(10, info, size=size)
    for code in (0, 1, 7, 8, 9, 11, 255):
        pair.signal(code, 65)

    # Responses to our connection requests publish both bytes of the
    # saved destination, even if another user changes the argument slot.
    for service, remote in REMOTE.items():
        pair.prepare(service)
        pair.replace_after(ARGUMENT+1, 0x12, controller("channel_argument"), pack("<H", 0x2356))
        pair.signal(3, 0x1278)
        require(pair.factory.read(CONTROLLER+remote, "H") == (0x1278,),
                "Connection response uses the original CID")

    for code, target in ((4, 65), (6, 65), (10, 2), (10, 3)):
        for address, data in ((controller("connection_handle"), b"\x37"),
                              (controller("request_id"), b"\x29")):
            pair.prepare()
            pair.replace_after(ARGUMENT+1, 0, address, data)
            events = pair.signal(code, target, 0x1252)
            require(events[0][2][0] == 0x30 and events[0][2][9] == 13,
                    "Signaling reply keeps the connection handle and identifier")
            require(pair.factory.read(controller("request_id"), "B") == (13,),
                    "Signaling publishes the identifier again")

    for old, current in ((2, 3), (3, 2)):
        pair.prepare()
        pair.replace_after(ARGUMENT+1, 0, PACKET+12, bytes([current]))
        events = pair.signal(10, old)
        require(events[0][2][12] == old, "Information request uses the saved type")

    for original in (ARGUMENT, SOURCE):
        pair.prepare()
        pair.replace_after(SOURCE+1, 0x12, CONTROLLER+original, pack("<H", 0x2468))
        events = pair.signal(6, 65, 0x1252)
        require(events[0][2][12:16] == pack("<HH", 65, 0x1252),
                "Disconnect echoes both original CIDs")

    # The scan command precedes the incoming interrupt CID copy.
    for source in (0x51, 0x1342, 0x2185):
        pair.prepare(INTERRUPT, incoming=1)
        for cpu in pair.both:
            cpu.handoff = (1, PACKET+14, source)
        events = pair.signal(2, INTERRUPT, 0x1456)
        require(all(cpu.handoff is None and
                    cpu.read(controller("channels.remote_interrupt"), "H") == (source,)
                    for cpu in pair.both), "Interrupt CID after scan command")
        require(events[1][2][14:16] == pack("<H", source), "Connection reply uses updated CID")

    # The scan command can replace the complete local channel. Once the
    # peer CID is stored, only the high byte of the local CID is sampled again.
    pair.prepare(INTERRUPT, incoming=1)
    for cpu in pair.both:
        cpu.handoff = (1, controller("channels"), 0x1678)
    events = pair.signal(2, INTERRUPT, 0x1456)
    require(events[1][2][12:14] == pack("<H", 0x1678), "Local CID after scan")
    for service, remote in REMOTE.items():
        pair.prepare(service)
        pair.replace_after(remote+1, 0x14, controller("channels"), pack("<H", 0x23AB))
        events = pair.signal(2, service, 0x1456)
        require(pair.factory.read(CONTROLLER+LOCAL[service], "H") == (67,) and
                events[0][2][12:14] == pack("<H", 0x2343), "Allocated low and live high CID")

    # An incoming request keeps the selected service up to the response
    # and looks it up again after delaying. A successful outgoing connection
    # configures the service for which the response was received.
    pair.prepare(INTERRUPT)
    pair.replace_after(LOCAL[INTERRUPT], 67, controller("channel_service"), bytes([SDP]))
    events = pair.signal(2, INTERRUPT, 0x1456)
    require(events[0][2][14:16] == pack("<H", 0x1456) and
            events[-1][2][12:14] == pack("<H", 0x1250), "Delayed service selection")
    pair.prepare(CONTROL)
    pair.replace_after(REMOTE[CONTROL]+1, 0x14, controller("channel_service"), bytes([SDP]))
    events = pair.signal(3, 0x1457)
    require(events[0][2][12:14] == pack("<H", 0x1457), "Outgoing service selection")

    # A disconnect snapshots the flags before publishing the offline
    # state, then updates the live word if a retry was requested.
    for previous, current in ((0, 1 << 19), (1 << 19, 0x80)):
        pair.prepare(flags=previous)
        for cpu in pair.both:
            cpu.write(controller("link_state"), "B", 0)
        pair.replace_after(field("Controller.hid_ready"), 0, controller("flags"),
                           pack("<I", current))
        pair.signal(6, 65, 0x1251)
        expected = current | (1 << 29) if previous else current
        require(pair.factory.read(controller("flags"), "I") == (expected,), "Live retry flags")
        if previous:
            require(pair.factory.read(controller("retry_action"), "BB") == (1, 10),
                    "Retry action and delay")

    # Closing the HID control channel answers the old ACL handle first.
    # The following HCI Disconnect samples the live byte after delivery.
    for handle in (0x73, 0xa5):
        pair.prepare()
        for cpu in pair.both:
            cpu.handoff = (2, controller("connection_handle"), 0xff00 | handle)
        events = pair.signal(6, 65, 0x1251)
        require(all(cpu.handoff is None for cpu in pair.both), "HID disconnect handle handoff")
        require(events[0][2][:2] == pack("<H", 0x2030), "Reply on original ACL handle")
        require(events[1] == ("hci", 1, pack("<HBHB", 0x0406, 3, handle, 0x13)),
                "HCI Disconnect on current handle")

    # The disconnect response echoes the original CID. The subsequent
    # HID connection decision follows the live source after the callback.
    for pending, current in ((0x1250, 0x1342), (0x1342, 0x1250)):
        pair.prepare()
        for cpu in pair.both:
            cpu.handoff = (2, controller("source_channel"), current)
        events = pair.signal(6, 65, pending)
        require(all(cpu.handoff is None for cpu in pair.both), "Disconnect handoff")
        require(events[0][2][14:16] == pack("<H", pending), "Echo disconnected CID")
        require(len(events) == 1 + (current == 0x1250), "HID setup after SDP disconnect")

    pair.prepare()
    pair.signal(2, CONTROL, 0x1571)
    pair.signal(4, 67)
    pair.signal(5, 67)
    pair.signal(2, INTERRUPT, 0x1572)
    pair.signal(4, 68)
    pair.signal(5, 68)
    require(pair.factory.read(controller("hid_ready"), "B") == (1,), "HID link ready")

    # A connection response publishes both peer CID octets before
    # sampling the full local CID, unlike the incoming request above.
    for service, remote in REMOTE.items():
        pair.prepare(service)
        pair.replace_after(remote+1, 0x14, controller("channels"), pack("<H", 0x23AB))
        pair.signal(3, 0x1457)
        require(pair.factory.read(CONTROLLER+remote, "H") == (0x1457,) and
                pair.factory.read(CONTROLLER+LOCAL[service], "H") == (0x23AB,),
                "Outgoing CID order")

    pair.prepare(0x15)
    channels = pair.factory.load(controller("channels"), 14)
    pair.signal(3, 0x1457)
    require(pair.factory.load(controller("channels"), 14) == channels,
            "Unrecognized PSM keeps CIDs")
    return pair.results()
