"""Two ACL peers, each running in both the rebuilt and original controller."""

from struct import pack

import pytest

from addresses import at, field
from machine import require
from test_diff_discovery import PEER, RANDOM, event
from test_diff_lmp_legacy import process, setup
from test_diff_lmp_slave import incoming
from test_diff_sniff import classic, pop

LOCAL = PEER[::-1]
KEY_BUDGET = 20000000


def initiator(elf, app):
    pair, link = setup(elf, app)
    for cpu in pair.both:
        cpu.store(at("hci_info", "address"), LOCAL)
        # Enable Secure Simple Pairing on both feature pages of both devices.
        for byte, value in ((classic("features[6]"), 8), (classic("extended_features[0]"), 1),
                            (at("hci_info", "features[0][6]"), 8),
                            (at("hci_info", "features[1][0]"), 1)):
            cpu.write(byte, "B", value)
    require(process(pair, command=0x40c) == (5, 66), "Request local capability")
    require(event(pair) == b"\x31\x06"+PEER, "Peer address")
    return pair, link


def exchange(elf, app, initiator_role):
    outgoing, master = initiator(elf, app)
    incoming_link, slave = incoming(elf, app)
    for cpu in incoming_link.both:
        cpu.store(at("hci_info", "address"), PEER)
        cpu.store(slave + field("RadioLink.address"), LOCAL)
        cpu.regs[RANDOM] = 0x87654321

    # Pairing follows the initiator even when it is the peripheral.
    # Start at capability exchange with the selected baseband roles.
    if initiator_role:
        for pair, role in ((outgoing, 1), (incoming_link, 0)):
            for cpu in pair.both:
                cpu.write(classic("role"), "B", role)

    def relay(sender, link, receiver, opcode, state):
        data = pop(sender, link)
        expected = opcode | initiator_role
        require(data and data[0] == expected, f"Expected LMP {expected:#x}")
        observed = process(receiver, data, budget=KEY_BUDGET)
        require(observed == state, f"LMP {opcode:#x} -> {observed}, expected {state}")

    def send(opcode, stage, step):
        relay(outgoing, master, incoming_link, opcode, (stage, step))

    def reply(opcode, stage, step):
        relay(incoming_link, slave, outgoing, opcode, (stage, step))

    def capability(pair, stage):
        result = process(pair, command=0x42b, parameters=pack("<III", 1, 0, 0), budget=KEY_BUDGET)
        require(result == stage, "Display with confirmation")

    capability(outgoing, (5, 28))
    send(0xfe, 6, 66)
    require(event(incoming_link) == b"\x32\x09"+LOCAL+b"\x01\0\0", "Initiator capability")
    require(event(incoming_link) == b"\x31\x06"+LOCAL, "Ask responder host")
    capability(incoming_link, (6, 67))
    reply(0xfe, 5, 69)
    require(event(outgoing) == b"\x32\x09"+PEER+b"\x01\0\0", "Responder capability")

    send(0x7a, 6, 68)
    for index in range(3):
        reply(6, 5, 67 if index == 2 else 70)
        send(0x7c, 6, 69 if index == 2 else 68)
    reply(6, 5, 67)
    reply(0x7a, 5, 68)
    for index in range(3):
        send(6, 6, 71 if index == 2 else 70)
        reply(0x7c, 5, 73 if index == 2 else 68)
    reply(0x7e, 5, 72)
    send(6, 6, 71)
    send(0x80, 6, 72)
    reply(6, 5, 71)
    reply(0x80, 5, 74)
    send(6, 6, 74)
    left, right = event(outgoing), event(incoming_link)
    require(left[:8] == b"\x33\x0a"+PEER and right[:8] == b"\x33\x0a"+LOCAL and
            left[8:] == right[8:], "Same comparison value on both displays")

    require(process(outgoing, command=0x42c) == (5, 78), "Initiator confirms")
    require(process(incoming_link, command=0x42c) == (6, 74), "Responder confirms")
    send(0x82, 6, 78)
    reply(6, 5, 77)
    reply(0x82, 1, 35)
    send(6, 12, 36)

    for pair, address in ((outgoing, PEER), (incoming_link, LOCAL)):
        require(event(pair) == b"\x36\x07\0"+address, "Pairing complete")
        require(pair.factory.read(classic("pairing"), "I") == (0,), "Pairing storage released")

    send(0x16, 12, 35)
    reply(0x18, 1, 36)
    reply(0x16, 7, 44)
    send(0x18, 8, 44)
    left, right = event(outgoing), event(incoming_link)
    require(left[:8] == b"\x18\x17"+PEER and right[:8] == b"\x18\x17"+LOCAL and
            left[8:] == right[8:], "Matching HCI link key notifications")
    require(event(outgoing) == b"\x06\x03\0\x08\0", "Mutual authentication")
    require(pop(outgoing, master) is None and pop(incoming_link, slave) is None, "Empty queues")
    counts, coverage = outgoing.results()
    other, offsets = incoming_link.results()
    return counts+other, coverage | offsets


@pytest.mark.sdk
def test_lmp_association(elf, app):
    master, first = exchange(elf, app, 0)
    slave, second = exchange(elf, app, 1)
    return master+slave, first | second
