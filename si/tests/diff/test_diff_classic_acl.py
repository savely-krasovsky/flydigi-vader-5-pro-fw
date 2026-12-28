"""Deliver whole Classic ACL packets through signaling, SDP and both HID channels."""

from itertools import product
from struct import pack, pack_into

from addresses import at, field, size
from board import CONTROLLER, controller, packet
from machine import require
from test_diff_signaling import ClassicPair, PACKET

SDP, CONTROL, INTERRUPT = 64, 65, 66
# The last byte of the channel, which the receiver publishes with the header.
CHANNEL_HIGH = field("Controller.channel_argument") + 1


def test_classic_acl(elf, app):
    pair = ClassicPair(elf, app)
    for cpu in pair.both:
        cpu.cpu.set_reg("icfg", 0x300)  # Tasks run with interrupts enabled.
    pair.windows += ((at("board", "pairing"), size("Board") - field("Board.pairing")),
                     (at("wireless_level"), 1), (at("usb_level"), 1))

    def receive(channel, payload):
        return pair.receive("host_acl", channel, payload)

    for mode in (18, 19):
        pair.prepare(mode=mode)
        for command in range(256):
            for report in (0, 4):
                receive(CONTROL, bytes([command, report]))
        receive(0x1ff, bytes(32))

    for override, left, right in product((0, 1, 2), (0, 1, 50, 100), (0, 1, 67, 100)):
        pair.prepare(mode=19)
        for cpu in pair.both:
            cpu.write(controller("rumble_override"), "B", override)
        receive(INTERRUPT, bytes([0xa2, 3, 15, 0, 0, left, right, 100, 0, 0]))
        if not (override & 1):
            require(pair.factory.read(at("board", "left"), "BB") == (left*255//100, right*255//100),
                    "Xbox rumble levels in Main report")
            original, rebuilt = (cpu.transfer(packet(0x24)) for cpu in pair.both)
            require(original == rebuilt and
                    original[12:14] == bytes([left*255//100, right*255//100]),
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
            cpu.write(controller("hid_ready"), "B", ready)
            cpu.write(controller("switch_usb"), "B", 1)
        request = bytes([0xa2, 1, 4]) + bytes(8) + bytes([subcommand, 16, 96, 0, 0, 12]) + bytes(33)
        receive(INTERRUPT, request)
        require(pair.factory.read(controller("switch_usb"), "B") == (0,), "Wireless Switch output")
    for length in (11, 22, 64, 92):
        data = bytes([0xa2, 0x11])+pair.rng.randbytes(length-2)
        receive(INTERRUPT, data)
        require(pair.factory.load(controller("mcu_mailbox"), length+8) ==
                pair.factory.load(PACKET, length+8),
                "ACL header retained in MCU queue")
    # The dispatch key is retained even if the HCI buffer is reused
    # after publishing the channel argument.
    pair.prepare(mode=19)
    pair.replace_after(CHANNEL_HIGH, 0, PACKET+9, bytes([0]))
    (_, _, reply), = receive(CONTROL, bytes([0x41, 4, 0, 0, 0, 0]))
    require(reply[-1] == 2, "GET_REPORT uses the saved report ID")

    # The left level was captured with the header. The right level and
    # both timeout decisions read from the current report.
    for left, new_left in ((50, 0), (0, 50)):
        pair.prepare(mode=19)
        for cpu in pair.both:
            cpu.write(controller("rumble_override"), "B", 0)
            cpu.write(controller("rumble.timeout"), "BB", 2, 3)
        pair.replace_after(CHANNEL_HIGH, left, PACKET+9, bytes([1, 15, 0, 0, new_left, 80]))
        receive(INTERRUPT, bytes([0xa2, 3, 15, 0, 0, left, 10, 100, 0, 0]))
        require(pair.factory.read(controller("rumble.timeout"), "BB") ==
                (30 if new_left else 2, 30),
                "Xbox timer reads the updated report")
        original, rebuilt = (cpu.transfer(packet(0x24)) for cpu in pair.both)
        require(original == rebuilt and original[12:14] == bytes([left*255//100, 204]),
                "Xbox level capture on the next Main poll")
        pair.check("exchange_receive")

    for report, queue, first, offset in ((0x10, field("Controller.switch_rumble"), 0x10, 9),
                                         (0x11, field("Controller.mcu_mailbox"), 0x30, 0)):
        pair.prepare()
        pair.replace_after(queue, first, PACKET+offset+1, bytes([0x47]))
        receive(INTERRUPT, bytes([0xa2, report])+bytes(20))
        require(pair.factory.read(CONTROLLER+queue+1, "B") == (0x47,),
                "Switch output copies the next byte after writing the previous one")
    return pair.results()


def test_sdp(elf, app):
    pair = ClassicPair(elf, app)

    def receive(request):
        return pair.receive("host_acl", SDP, request)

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
            cpu.write(controller("sdp_phase"), "B", 0)
        (_, _, reply), = receive(pdu)
        require(reply[8:11] == b"\7\x23\x45", "Attribute search transaction")

    pair.prepare()
    pair.replace_after(CHANNEL_HIGH, 0x35, PACKET+9, bytes([0, 0x61, 0, 12]))
    request = bytes.fromhex("02 23 45 00 0a 35 03 19 00 00 01 00 00 00 00")
    (_, _, reply), = receive(request)
    require(reply[9:11] == bytes([0x23, 0x61]) and reply[14] == 2,
            "Saved transaction prefix and service search length")

    # An immediate search response retains the handle and transaction,
    # but looks up the live destination channel at reply time.
    for pdu, service in ((2, 1), (2, 0x12), (2, 0x2411), (2, 0x1201), (6, 0x1201)):
        for name, value in (("connection_handle", b"\x31"), ("sdp.transaction", b"\x56\x78"),
                            ("channels.remote_sdp", b"\x21\x43")):
            pair.prepare()
            pair.replace_after(field("Controller.sdp.transaction") + 1, 0x45, controller(name),
                               value)
            request = bytearray(17)
            pack_into(">BHH", request, 0, pdu, 0x2345, 12)
            pack_into("<H", request, 8, service)
            (_, _, reply), = receive(request)
            require(reply[0] == 0x30 and reply[9:11] == b"\x23\x45",
                    "Search reply handle and transaction")
            require(reply[6:8] == (value if name == "channels.remote_sdp" else
                                   pack("<H", 0x1250)),
                    "Search reply destination")

    # Publishing the idle transfer phase follows the lookup of the
    # record handle or UUID, even for a new search with no continuation.
    for request, offset, replacement in (
            (bytes.fromhex("04 00 01 00 0e 00 01 00 00 ff ff 35 05 0a 00 00 ff ff 00"), 16, 1),
            (bytes.fromhex("06 00 01 00 0c 35 03 19 11 24 ff ff 35 00 00 00 00"), 16, 0),
            (bytes.fromhex("06 00 01 00 0c 35 03 19 00 00 11 24 35 00 00 00 00"), 18, 0)):
        pair.prepare()
        reference = receive(request)
        pair.prepare()
        pair.replace_after(field("Controller.sdp_phase"), 0, PACKET+offset, bytes([replacement]))
        require(receive(request) == reference, "SDP selection before resetting continuation")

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
