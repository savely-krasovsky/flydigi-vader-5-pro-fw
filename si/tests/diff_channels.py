"""Check L2CAP channel allocation and H4 report framing against 3.6.0.5."""

from itertools import product
from random import Random
from struct import pack

from board import Board, CONTROLLER
from diff_memory import MemoryPair
from machine import require

BUFFER = 0x18200
STATE = CONTROLLER+176


class ChannelBoard(Board):
    request_ids = None
    change_at_copy = False
    change_at_restore = False

    def expect_request(self, identifier):
        # Six saved registers and RETS precede the 100-byte H4 buffer.
        self.frame = self.call_stack - 28 - 100
        self.store(self.frame, b"\xa5" * 100)
        self.identifier = identifier
        self.request_ids = [0xA5]

    def run(self, count):
        if self.request_ids is None:
            return super().run(count)
        steps = super().run(1)
        value, = self.read(self.frame + 10, "B")
        if self.request_ids[-1] != value:
            self.request_ids.append(value)
        if self.change_at_copy and self.read(self.frame + 16, "B") != (0xA5,):
            # The last byte of the template has just reached the workspace.
            self.write(CONTROLLER + 88, "BB", 0x52, 0x99)
            self.write(STATE, "H", 0xABCD)
            self.change_at_copy = False
            self.change_at_restore = True
        if self.change_at_restore and len(self.request_ids) == 4:
            self.write(CONTROLLER + 88, "B", 0x68)
            self.change_at_restore = False
        return steps

    def hci_send(self, kind, address, size, unused):
        if self.request_ids is not None:
            require(self.cpu.get_reg("sp") == self.frame, "Connection request stack frame")
            require(address == self.frame + 1 and size == 16, "Connection request ACL span")
            require(self.load(self.frame, 1) == bytes([kind]), "Staged H4 type")
            require(self.load(self.frame + 17, 83) == b"\xa5" * 83, "Unused signaling workspace")
            require(self.request_ids == [0xA5, self.identifier, 2, self.identifier],
                    "Connection request identifier writes")
            self.request_ids = None
        super().hci_send(kind, address, size, unused)


def compare(elf, app):
    rng = Random(0x1E0FB10)
    pair = MemoryPair(elf, app, ((CONTROLLER, 520), (BUFFER-8, 80), (0x28000, 0x3f00)), ChannelBoard)
    state = rng.randbytes(520)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.store(CONTROLLER, state)
    pair.call("channels_reset", 0x1E0310A)
    require(pair.factory.read(STATE, "7H") == (63, 0, 0, 0, 0, 0, 0), "No open channels")
    require(pair.factory.read(CONTROLLER+88, "4B") == (48, 0, 0, 0), "Default ACL handle")
    # A PSM is compared as a whole. Its low byte alone cannot select a service.
    for last, service, identifier in product((0, 63, 254, 255, 256, 65535),
                                              (0, 1, 17, 19, 255, 0x101, 0x113), (0, 255)):
        for cpu in pair.both:
            cpu.write(STATE, "H", last)
            cpu.write(CONTROLLER+89, "B", identifier)
            cpu.expect_request((identifier+1) & 255)
        pair.call("channels_connect", 0x1E0FB10, service)
        cid = (last+1) & 0xffff
        if cid > 255:
            cid = 68
        psm = service if service in (1, 19) else 17
        request = pack("<HHHHBBHHH", 0x2030, 12, 8, 1, 2, (identifier+1) & 255, 4, psm, cid)
        require(pair.factory.events == pair.rebuilt.events == [("hci", 2, request)], "Connect request")
    for size in (0, 1, 2, 8, 64, 250, 251, 255, 256, 1024, 65535):
        for cpu in pair.both:
            cpu.write(STATE+8, "H", 0xabcd)
        pair.call("hid_input_header", 0x1E0518E, size, BUFFER)
        require(pair.factory.read(BUFFER, "BHHHHB") ==
                (2, 0x2030, (size+5) & 65535, (size+1) & 65535, 0xabcd, 0xa1), "ACL and L2CAP lengths")
    for status in (0, 1, 2, 4, 0x80, 0xff):
        pair.call("hid_send_status", 0x1E051C4, status)
        packet = pack("<HHHHBBB", 0x2030, 7, 3, 0xabcd, 0xa1, 2, status)
        require(pair.factory.events == pair.rebuilt.events == [("hci", 2, packet)], "HID status")
    require(pair.factory.read(CONTROLLER+452, "I") == (90,), "Host ACL accounting")
    # The CID and identifier were allocated before copying. The handle
    # comes from the interval between the final copy and identifier restore.
    for cpu in pair.both:
        cpu.write(STATE, "H", 63)
        cpu.write(CONTROLLER + 88, "BB", 0x30, 0x7E)
        cpu.expect_request(0x7F)
        cpu.change_at_copy = True
    pair.call("channels_connect", 0x1E0FB10, 19)
    request = pack("<HHHHBBHHH", 0x2052, 12, 8, 1, 2, 0x7F, 4, 19, 64)
    for cpu in pair.both:
        require(not cpu.change_at_copy and not cpu.change_at_restore, "Connect copy boundaries")
        require(cpu.read(CONTROLLER + 88, "BB") == (0x68, 0x99) and cpu.read(STATE, "H") == (0xABCD,),
                "Retain updated channel state")
        require(cpu.events == [("hci", 2, request)], "Connect request snapshots")
    return pair.results()
