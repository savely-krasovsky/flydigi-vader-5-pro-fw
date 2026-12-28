"""Saved-key and PIN workflows through the real BR/EDR dispatcher and SDK."""

from struct import pack

import pytest

from addresses import field, size
from machine import require
from test_diff_discovery import DATA, PEER, RANDOM, event, intervals
from test_diff_lmp_release import DecoderPort, connected, delays
from test_diff_sniff import FIRST, classic, pop

REQUEST = DATA+64
RANDOM_WORD = 0x45230167


def setup(elf, app):
    pair, link = connected(elf, app, DecoderPort)
    for cpu in pair.both:
        cpu.regs[RANDOM] = RANDOM_WORD
        cpu.write(classic("phase"), "BB", 0, 26)
        cpu.write(classic("encryption_flags"), "B", 1)
        cpu.write(classic("role_handler"), "I", cpu.symbols["lmp_master"])
    return pair, link


def process(pair, packet=b"", command=0, parameters=b"", *, budget=300000):
    for cpu in pair.both:
        cpu.store(REQUEST, pack("<I", command) + parameters.ljust(20, b"\0"))
        if packet:
            cpu.write(DATA + field("ReceivePacket.length"), "H", len(packet))
            cpu.store(DATA + field("ReceivePacket.data"), packet)
    pair.call("lmp_process", FIRST, DATA if packet else 0, REQUEST, budget=budget)
    return pair.factory.read(classic("phase"), "BB")


@pytest.mark.sdk
def test_key(elf, app):
    pair, link = setup(elf, app)
    require(process(pair, command=0x40b, parameters=bytes(range(16))) == (1, 35), "Use saved key")
    require(pop(pair, link) == b"\x16"+pack("<I", RANDOM_WORD)*4, "Challenge")
    cipher, = pair.factory.read(classic("cipher"), "I")
    require(cipher, "Pending response workspace")
    pending = pair.factory.load(cipher, size("EncryptionState"))
    for opcode in (0, 6, 8, 22, 32):
        pair.call("lmp_master_key", FIRST, opcode)
        for cpu in pair.both:
            require(cpu.read(classic("step"), "B") == (35,), "Still waiting for the peer response")
            require(cpu.read(classic("cipher"), "I") == (cipher,) and
                    cpu.load(cipher, size("EncryptionState")) == pending,
                    "Unrelated operation keeps the current workspace")
    reply = pair.factory.load(cipher + field("EncryptionState.response"), 4)
    require(process(pair, b"\x18"+reply) == (7, 44), "Key accepted")
    require(event(pair) == bytes.fromhex("06 03 00 0800"), "Authentication succeeded")
    require(pair.factory.read(classic("cipher"), "I") == (0,), "Response workspace released")
    require(intervals(pair) == [200], "Encryption timeout active")
    require(process(pair, command=0x413) == (7, 39), "Host starts encryption")
    require(pop(pair, link) == b"\x1e\1", "Mode request")
    require(intervals(pair) == [], "Timeout cancelled")
    require(process(pair, bytes([6, 15])) == (7, 41), "Negotiate key size")
    require(pop(pair, link) == b"\x20\x10", "Full key size")
    require(process(pair, bytes([6, 16])) == (7, 43), "Start encryption")
    require(pop(pair, link) == b"\x22"+pack("<I", RANDOM_WORD)*4, "Start request")
    require(process(pair, bytes([6, 17])) == (10, 0), "Encrypted link")
    require(event(pair) == bytes.fromhex("08 04 00 0800 01"), "Encryption event")
    return pair.results()


def check_pin_wait(pair, step):
    pair.call("lmp_master_pin", FIRST, 0, 0, DATA, REQUEST)
    require(pair.factory.read(classic("phase"), "BB") == (3, step), "Ignore an unrelated opcode")


@pytest.mark.sdk
def test_pin(elf, app):
    pair, link = setup(elf, app)
    require(process(pair, command=0x40c) == (3, 65), "Request PIN if no stored key")
    require(event(pair) == b"\x16\x06"+PEER, "PIN event")
    check_pin_wait(pair, 65)
    require(process(pair, command=0x40d, parameters=pack("<I", 4)+b"1234") == (3, 31), "PIN reply")
    require(pop(pair, link)[0] == 16, "Initial random")
    check_pin_wait(pair, 31)
    require(process(pair, bytes([6, 8])) == (3, 33), "Initial value accepted")
    require(pop(pair, link)[0] == 18, "Local combination key")
    check_pin_wait(pair, 33)
    require(process(pair, b"\x12"+bytes(range(16))) == (3, 35), "Remote combination key")
    require(pop(pair, link)[0] == 22, "Challenge")
    check_pin_wait(pair, 35)
    cipher, = pair.factory.read(classic("cipher"), "I")
    reply = pair.factory.load(cipher + field("EncryptionState.response"), 4)
    require(process(pair, b"\x18"+reply) == (3, 36), "Peer response")
    check_pin_wait(pair, 36)
    require(process(pair, b"\x17"+bytes(range(16))) == (7, 44), "Mutual authentication")
    require(pop(pair, link)[0] == 25, "Slave transaction response")
    require(event(pair) == bytes.fromhex("06 03 00 0800"), "Authenticated")
    require(event(pair) == bytes([24, 23])+PEER+pair.factory.load(classic("link_key"), 16)+b"\0",
            "New link key")
    return pair.results()


@pytest.mark.sdk
def test_failure(elf, app):
    pair, link = setup(elf, app)
    process(pair, command=0x40b, parameters=bytes(range(16)))
    pop(pair, link)
    process(pair, bytes([24, 7, 1, 3, 4]))
    delays(pair, 1, 20)
    require(event(pair) == bytes.fromhex("06 03 05 0800"), "Failed authentication")
    require(event(pair) == bytes.fromhex("03 0b 05 0800")+PEER+b"\1\0", "Failed connection")
    require(pop(pair, link) == bytes([14, 5]), "Detach")
    counts, covered = pair.results()

    for reason in (6, 19):
        pair, link = setup(elf, app)
        require(process(pair, command=0x40c) == (3, 65), "Request a PIN")
        require(event(pair) == bytes([22, 6])+PEER, "PIN needed")
        if reason == 6:
            require(process(pair, command=0x40e) == (3, 65), "Host declines PIN entry")
        else:
            process(pair, command=0x40d, parameters=pack("<I", 4)+b"1234")
            require(pop(pair, link)[0] == 16, "Initial random")
            require(process(pair, bytes([8, 8, 19])) == (3, 31), "Peer rejects initial random")
        require(pop(pair, link) == bytes([14, reason]), "Distinct PIN rejection reasons")
        require(event(pair) is None and pop(pair, link) is None, "Stop the exchange at detach")
        calls, reached = pair.results()
        counts += calls
        covered |= reached
    return counts, covered
