"""BR/EDR packet headers and queue ownership."""

import pytest

from addresses import at, field
from baseband import CONTROL, EXCHANGE, FRAME, LINK, Radio, USER


@pytest.fixture
def radio(elf):
    radio = Radio(elf=elf)
    radio.call("bulk_start")
    return radio


def test_descriptor(radio):
    radio.write(FRAME + field("RadioFrame.link_control"), "HH", 0x1234, 0xFFFF)
    radio.write(FRAME + field("RadioFrame.tx_control"), "BB", 0x17, 0xCF)
    radio.call("radio_tx_prepare", FRAME, 1, at("acl_tx_pool", "[18]"), 17, 3, 6)
    assert radio.read(FRAME + field("RadioFrame.tx_pointer"), "2H") == (0, 72)
    assert radio.read(FRAME + field("RadioFrame.link_control[0]"), "4H") == (0x1234, 0xC0B6, 0, 143)
    radio.call("radio_tx_clear", FRAME, 1)
    assert radio.read(FRAME + field("RadioFrame.tx_control"), "BB") == (0x17, 0xCE)


def test_separate_queues(radio):
    call = radio.call
    packets = []
    for channel in (2, 3, 1):
        packet = call("transmit_alloc", 17)
        radio.write(packet + field("TransmitPacket.llid"), "B", channel)
        call("radio_enqueue", LINK, packet)
        packets.append(packet)
    for queue, packet in zip((USER, CONTROL, USER), packets):
        assert call("transmit_front", queue) == packet
        call("transmit_release", packet)
    for queue in (USER, CONTROL):
        assert call("transmit_front", queue) == 0
    assert call("lbuf_free_space", EXCHANGE) == 3000


def test_link_manager(radio):
    connection, descriptor = at("connections", "[0]"), LINK+1024
    radio.write(connection + field("LmpConnection.link"), "I", LINK)
    radio.write(connection + field("LmpConnection.role"), "B", 1)
    radio.store(descriptor, b"eEvVMPSDGA11\0")
    radio.call("lmp_request", connection, descriptor, 0, 1, 2, 3, 5, 0x0E, 0x13)
    request = radio.call("transmit_front", CONTROL)
    assert radio.read(request, "8B2H") == (4, 5, 2, 3, 5, 31, 3, 3, 2, 0)
    assert radio.load(request + field("TransmitPacket.data"), 2) == b"\x0f\x13"
    radio.call("transmit_release", request)
    radio.store(descriptor, b"11\0")
    radio.call("lmp_response", connection, descriptor, 6, 7)
    reply = radio.call("transmit_front", CONTROL)
    assert radio.load(reply + field("TransmitPacket.data"), 2) == b"\x06\x07"


def test_setup_and_detach_sent_once(radio):
    connection = at("connections", "[0]")
    radio.write(connection + field("LmpConnection.link"), "I", LINK)
    for reason in (0x13, 0x16):
        radio.call("lmp_setup_complete", connection)
        radio.call("lmp_detach", connection, reason)
    assert radio.read(connection + field("LmpConnection.error"), "B") == (0x13,)
    assert not radio.call("lmp_detach_idle")
    for expected in (b"\x62", b"\x0e\x13"):
        packet = radio.call("transmit_front", CONTROL)
        assert radio.load(packet + field("TransmitPacket.data"), len(expected)) == expected
        radio.call("transmit_release", packet)
    assert radio.call("transmit_front", CONTROL) == 0
