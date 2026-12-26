"""Deliver whole Classic ACL packets through signaling, SDP and both HID channels."""

from itertools import product
from struct import pack, pack_into

from board import CONTROLLER, packet
from diff_signaling import ClassicPair, PACKET
from machine import require

SDP, CONTROL, INTERRUPT = 64, 65, 66


def compare(elf, app):
    pair = ClassicPair(elf, app)
    pair.windows += ((0x29BC, 16), (0x72D8, 2))

    def receive(channel, payload):
        return pair.receive("classic_acl", channel, payload)

    for mode in (18, 19):
        pair.prepare(mode=mode)
        for command in range(256):
            for report in (0, 4):
                receive(CONTROL, bytes([command, report]))
        receive(0x1ff, bytes(32))

    for override, left, right in product((0, 1, 2), (0, 1, 50, 100), (0, 1, 67, 100)):
        pair.prepare(mode=19)
        for cpu in pair.both:
            cpu.write(CONTROLLER+312, "B", override)
        receive(INTERRUPT, bytes([0xa2, 3, 15, 0, 0, left, right, 100, 0, 0]))
        if not (override & 1):
            require(pair.factory.read(0x29c9, "BB") == (left*255//100, right*255//100),
                    "Xbox rumble levels in Main report")
            original, rebuilt = (cpu.transfer(packet(0x24)) for cpu in pair.both)
            require(original == rebuilt and original[12:14] == bytes([left*255//100, right*255//100]),
                    "Xbox rumble on the next Main poll")
            pair.check("exchange_receive")
    for mode in (18, 19):
        for report in range(256):
            pair.prepare(mode=mode)
            receive(INTERRUPT, bytes([0xa2, report])+pair.rng.randbytes(48))
        for tx in (0, 0xa0, 0xa1, 0xa3):
            receive(INTERRUPT, bytes([tx, 1])+pair.rng.randbytes(48))
    for ready, subcommand in product((0, 1), (1, 2, 3, 4, 8, 16, 33, 34, 48, 64, 72, 255)):
        pair.prepare()
        for cpu in pair.both:
            cpu.write(CONTROLLER+444, "B", ready)
            cpu.write(CONTROLLER+520, "B", 1)
        request = bytes([0xa2, 1, 4]) + bytes(8) + bytes([subcommand, 16, 96, 0, 0, 12]) + bytes(33)
        receive(INTERRUPT, request)
        require(pair.factory.read(CONTROLLER+520, "B") == (0,), "Wireless Switch output")
    for length in (11, 22, 64, 92):
        data = bytes([0xa2, 0x11])+pair.rng.randbytes(length-2)
        receive(INTERRUPT, data)
        require(pair.factory.load(CONTROLLER+2632, length+8) == pair.factory.load(PACKET, length+8),
                "ACL header retained in MCU queue")
    return pair.results()


def compare_sdp(elf, app):
    pair = ClassicPair(elf, app)

    def receive(request):
        return pair.receive("classic_acl", SDP, request)

    for mode, service, size in product((18, 19), (1, 0x12, 0x2411, 0x1201), (10, 12)):
        pair.prepare(mode=mode)
        pdu = bytearray(5+size)
        pack_into(">BHH", pdu, 0, 2, 0x2345, size)
        pack_into("<H", pdu, 10 if size == 10 else 8, service)
        (_, _, reply), = receive(pdu)
        require(reply[8:11] == b"\3\x23\x45", "Service search transaction")
        require(reply[14] == {1: 2, 0x12: 1, 0x2411: 1}.get(service, 0), "Record count")
        pdu[0] = 6
        pdu[-1] = 0
        for cpu in pair.both:
            cpu.write(CONTROLLER+94, "B", 0)
        (_, _, reply), = receive(pdu)
        require(reply[8:11] == b"\7\x23\x45", "Attribute search transaction")

    for mode, record in product((18, 19), (0, 1)):
        pair.prepare(mode=mode)
        request = bytearray.fromhex("04 00 01 00 0e 00 01 00 00 ff ff 35 05 0a 00 00 ff ff 00")
        request[8] = record
        for transaction in range(1, 12):
            request[2] = transaction
            (_, _, reply), = receive(request)
            require(reply[8:11] == bytes([5, 0, transaction]), "Attribute transaction")
            end = 15 + int.from_bytes(reply[13:15], "big")
            if reply[end:] == b"\0":
                break
            request[18:] = reply[end:]
            request[4] = len(request) - 5
        else:
            raise AssertionError("Attribute query did not terminate")
    return pair.results()
