"""Check L2CAP channel allocation and H4 report framing against 3.6.0.5."""

from itertools import product
from random import Random
from struct import pack

from addresses import field, size
from board import CONTROLLER, Board, controller
from machine import require
from test_diff_memory import MemoryPair

BUFFER = 0x18200
STACK_PAGES = 0x28000, 0x3F00
STATE = controller("channels")


class ChannelBoard(Board):
    request_ids = None
    change_at_copy = False
    change_at_restore = False

    def expect_request(self, identifier):
        # The saved registers and RETS precede the 100-byte H4 buffer. The
        # factory code saves one register more.
        self.frame = self.call_stack - (28 if self.factory else 24) - 100
        self.store(self.frame, b"\xa5" * 100)
        self.identifier = identifier
        self.request_ids = [0xA5]

    def run(self, count):
        if self.request_ids is None:
            return super().run(count)
        steps = super().run(1)
        value, = self.read(self.frame + field("ConnectionRequest.identifier"), "B")
        if self.request_ids[-1] != value:
            self.request_ids.append(value)
        last = self.frame + field("ConnectionRequest.source[1]")
        if self.change_at_copy and self.read(last, "B") != (0xA5,):
            # The last byte of the template has just reached the workspace.
            self.write(controller("connection_handle"), "BB", 0x52, 0x99)
            self.write(STATE, "H", 0xABCD)
            self.change_at_copy = False
            self.change_at_restore = True
        if self.change_at_restore and len(self.request_ids) == 4:
            self.write(controller("connection_handle"), "B", 0x68)
            self.change_at_restore = False
        return steps

    def hci_send(self, kind, address, length, unused):
        if self.request_ids is not None:
            require(self.cpu.get_reg("sp") == self.frame, "Connection request stack frame")
            total = size("ConnectionRequest")
            require(address == self.frame + 1 and length == total - 1,
                    "Connection request ACL span")
            require(self.load(self.frame, 1) == bytes([kind]), "Staged H4 type")
            require(self.load(self.frame + total, 100 - total) == b"\xa5" * (100 - total),
                    "Unused signaling workspace")
            require(self.request_ids == [0xA5, self.identifier, 2, self.identifier],
                    "Connection request identifier writes")
            self.request_ids = None
        super().hci_send(kind, address, length, unused)


def test_channels(elf, app):
    rng = Random(0x1E0FB10)
    pair = MemoryPair(elf, app, ((CONTROLLER, 520), (BUFFER-8, 80), STACK_PAGES), ChannelBoard)
    state = rng.randbytes(520)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.store(CONTROLLER, state)
    pair.call("channels_reset")
    require(pair.factory.read(STATE, "7H") == (63, 0, 0, 0, 0, 0, 0), "No open channels")
    require(pair.factory.read(controller("connection_handle"), "4B") == (48, 0, 0, 0),
            "Default ACL handle")
    # A PSM is compared as a whole. Its low byte alone cannot select a service.
    for last, service, identifier in product((0, 63, 254, 255, 256, 65535),
                                              (0, 1, 17, 19, 255, 0x101, 0x113), (0, 255)):
        for cpu in pair.both:
            cpu.write(STATE, "H", last)
            cpu.write(controller("signal_id"), "B", identifier)
            cpu.expect_request((identifier+1) & 255)
        pair.call("channels_connect", service)
        cid = (last+1) & 0xffff
        if cid > 255:
            cid = 68
        psm = service if service in (1, 19) else 17
        request = pack("<HHHHBBHHH", 0x2030, 12, 8, 1, 2, (identifier+1) & 255, 4, psm, cid)
        require(pair.factory.events == pair.rebuilt.events == [("hci", 2, request)],
                "Connect request")
    for length in (0, 1, 2, 8, 64, 250, 251, 255, 256, 1024, 65535):
        for cpu in pair.both:
            cpu.write(controller("channels.remote_interrupt"), "H", 0xabcd)
        pair.call("hid_input_header", length, BUFFER)
        require(pair.factory.read(BUFFER, "BHHHHB") ==
                (2, 0x2030, (length+5) & 65535, (length+1) & 65535, 0xabcd, 0xa1),
                "ACL and L2CAP lengths")
    # The Home report keeps the H4 type and a trailing zero in its allocation.
    # Neither byte goes to the ACL sender.
    for cpu in pair.both:
        cpu.observe_call("malloc", lambda count, *_, cpu=cpu: cpu.event("allocate", count))
        cpu.observe_call("free", lambda block, *_, cpu=cpu: cpu.event("free", cpu.load(block, 13)))
    for status in (0, 1, 2, 4, 0x80, 0xff):
        pair.call("hid_send_status", status)
        packet = pack("<HHHHBBB", 0x2030, 7, 3, 0xabcd, 0xa1, 2, status)
        expected = [("allocate", 24), ("hci", 2, packet), ("free", b"\x02" + packet + b"\x00")]
        require(pair.factory.events == pair.rebuilt.events == expected, "HID status")
    require(pair.factory.read(controller("acl_sent"), "I") == (90,), "Host ACL accounting")
    # The CID and identifier were allocated before copying. The handle
    # comes from the interval between the final copy and identifier restore.
    for cpu in pair.both:
        cpu.write(STATE, "H", 63)
        cpu.write(controller("connection_handle"), "BB", 0x30, 0x7E)
        cpu.expect_request(0x7F)
        cpu.change_at_copy = True
    pair.call("channels_connect", 19)
    request = pack("<HHHHBBHHH", 0x2052, 12, 8, 1, 2, 0x7F, 4, 19, 64)
    for cpu in pair.both:
        require(not cpu.change_at_copy and not cpu.change_at_restore, "Connect copy boundaries")
        require(cpu.read(controller("connection_handle"), "BB") == (0x68, 0x99) and
                cpu.read(STATE, "H") == (0xABCD,),
                "Retain updated channel state")
        require(cpu.events == [("hci", 2, request)], "Connect request snapshots")
    return pair.results()
