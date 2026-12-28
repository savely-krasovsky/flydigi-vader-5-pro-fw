"""BR/EDR Secure Simple Pairing on an allocated ACL link."""

from itertools import product

import pytest

from addresses import at, field, size
from machine import Machine, require
from test_diff_discovery import DATA, PEER, RANDOM, DiscoveryPort, event
from test_diff_kernel import KernelPair
from test_diff_lmp_legacy import RANDOM_WORD, REQUEST
from test_diff_lmp_release import connected
from test_diff_sniff import FIRST, classic, pop

PAIR = 0x19100


def pairing(path):
    """A field of the pairing workspace, which the test keeps at PAIR."""
    return PAIR + field(f"PairingState.{path}")

class PairingPort(Machine):
    ordered_windows = ((PAIR, 4), (pairing("remote_capability"), 4), (pairing("protocol"), 4))


def test_lmp_pair(elf, app):
    pair = KernelPair(elf, app, ((PAIR-4, size("PairingState")+8),), PairingPort)
    for local, remote, flags, oob in product(range(5), range(5), range(4), range(4)):
        # The unsupported extended capability with no mutual OOB
        # information would enter the firmware's assertion loop.
        if flags and 4 in (local, remote) and not {2, 3}.intersection((local, remote)) and oob != 3:
            continue
        for cpu in pair.both:
            cpu.write(PAIR, "BBB", local, oob & 1, flags & 1)
            cpu.write(pairing("remote_capability"), "BBB", remote, oob >> 1, flags >> 1)
            cpu.write(pairing("protocol"), "BB", 0xff, 9)
        pair.call("lmp_select_protocol", PAIR)
        protocol, bit = pair.factory.read(pairing("protocol"), "BB")
        if not flags or 3 in (local, remote) or max(local, remote) < 2:
            require((protocol, bit) == (0, 0), "Confirmation")
        elif 2 in (local, remote):
            require((protocol, bit) == (2, 9), "Passkey entry")
        else:
            require((protocol, bit) == (1, 9), "Out of band")
    return pair.results()


class PairingLink(DiscoveryPort):
    # Observe the link flags, context owner, fragment counts and pairing phase.
    ordered_windows = ((classic("mode_sync"), 4), (classic("pairing"), 4), (PAIR, 4),
                       (pairing("remote_capability"), 4), (pairing("major_type"), 8), (REQUEST, 8))


def setup(elf, app):
    pair, link = connected(elf, app, PairingLink)
    pair.windows += ((PAIR-4, size("PairingState")+8),)
    for cpu in pair.both:
        cpu.write(classic("pairing"), "I", PAIR)
        cpu.regs[RANDOM] = RANDOM_WORD
    return pair, link


@pytest.mark.sdk
def test_key(elf, app):
    pair, link = setup(elf, app)
    pair.call("lmp_prepare_public_key", FIRST, budget=20000000)
    require(pair.factory.read(pairing("major_type"), "BBB") == (1, 1, 48), "Encapsulated header")
    for offset in (0, 16, 32):
        for cpu in pair.both:
            cpu.store(DATA, cpu.load(pairing("local_key")+offset, 16))
        pair.call("lmp_receive_public_key", FIRST, DATA, budget=20000000)
        require(pop(pair, link) == bytes([6, 62]), "Accept public key fragment")
        require(pair.factory.read(pairing("remote_key_size"), "B") == (offset+16,),
                "Received key length")
        require(any(pair.factory.load(pairing("shared_key"), 24)) == (offset == 32), "Complete key")
    return pair.results()


@pytest.mark.sdk
def test_checks(elf, app):
    pair, link = setup(elf, app)
    local_address = at("hci_info", "address")
    for method in range(3):
        for cpu in pair.both:
            cpu.store(PAIR, bytes(range(size("PairingState"))))
            cpu.write(pairing("protocol"), "BB", method, 0)
            cpu.write(pairing("passkey"), "I", 123456)
            cpu.write(DATA, "I", 123456 if method == 2 else 0)
            cpu.store(DATA+4, bytes(12))
            cpu.store(DATA+16, cpu.load(pairing("remote_capability"), 3))
        pair.call("lmp_local_check", FIRST, DATA+32, budget=50000)
        output = pair.factory.load(DATA+32, 16)
        pair.call("lmp_accept_check", FIRST, budget=50000)
        require(pop(pair, link) == bytes([6, 65]), "Accept peer check")
        require(pop(pair, link) == b"\x82"+output, "Local check response")
        pair.call("lmp_request_check", FIRST, budget=50000)
        require(pop(pair, link) == b"\x82"+output, "Local check request")
        pair.call("f3_function", pairing("shared_key"), pairing("remote_random"),
                  pairing("local_random"), DATA, DATA+16,
                  link + field("RadioLink.address"), local_address, DATA+48, budget=50000)
        for valid in (1, 0):
            for cpu in pair.both:
                cpu.write(classic("encryption_status"), "H", 0x1004)
            if not valid:
                for cpu in pair.both:
                    cpu.write(DATA+48, "B", cpu.read(DATA+48, "B")[0] ^ 1)
            result = pair.call("lmp_verify_check", FIRST, DATA+48, result=True,
                               budget=50000)
            require(pair.factory.read(classic("encryption_status"), "H") == (0x3004,),
                    "Check received flag")
            require(result == valid, "Verify peer check")
    return pair.results()


@pytest.mark.sdk
def test_numbers(elf, app):
    pair, link = setup(elf, app)
    code = 123456
    for cpu in pair.both:
        cpu.store(pairing("local_key"), bytes(range(188)))
        cpu.write(pairing("protocol"), "BB", 0, 0)
        cpu.write(pairing("passkey"), "I", code)
    pair.call("lmp_verify_number", FIRST, result=True, budget=50000)
    require(pop(pair, link) == bytes([8, 64, 5]), "Incorrect confirmation")
    for bit in range(-1, 20):
        for cpu in pair.both:
            if bit == 0:
                cpu.write(pairing("protocol"), "B", 2)
            cpu.write(DATA, "B", 0 if bit < 0 else 0x80 | ((code >> bit) & 1))
        pair.call("f1_function", pairing("remote_key"), pairing("local_key"),
                  pairing("remote_random"), DATA, pairing("remote_commitment"),
                  budget=50000)
        action = pair.call("lmp_verify_number", FIRST, result=True, budget=100000)
        require(pop(pair, link) == bytes([6, 64]), "Accept peer number")
        if bit < 0:
            require(action == 3 and event(pair)[:8] == b"\x33\x0a"+PEER, "Confirm with host")
        elif bit < 19:
            require(action == 2 and
                    pop(pair, link) == b"\x7e"+pair.factory.load(pairing("local_commitment"), 16),
                    "Next passkey bit")
        else:
            require(action == 1 and pop(pair, link)[0] == 0x82, "Start DHKey check")
            require(pair.factory.read(pairing("passkey_bit"), "B") == (0,), "Round reset")
    return pair.results()


@pytest.mark.sdk
def test_responder(elf, app):
    pair, link = setup(elf, app)
    for bit in (0, 7, 19):
        for cpu in pair.both:
            cpu.store(PAIR, bytes(size("PairingState")))
            cpu.write(pairing("protocol"), "BB", 2, bit)
            cpu.write(classic("stage"), "BBB", 6, 71, 1)
            cpu.store(DATA + field("ReceivePacket.data") + 1, bytes(range(16)))
            cpu.write(REQUEST, "I", 0)
        pair.call("lmp_slave_pair", FIRST, 128, 0, DATA, REQUEST, budget=100000)
        require(pop(pair, link) == bytes([8, 64, 5]), "Reject unmatched confirmation")
        require(event(pair) == bytes([54, 7, 5])+PEER, "Failed pairing event")
        require(pair.factory.read(pairing("passkey_bit"), "B") == (bit+1,),
                "Round counted on rejection")
        step = 77 if bit == 19 else 73
        require(pair.factory.read(classic("phase"), "BB") == (6, step), "Advance after rejection")
    # The last round advanced to the check phase. An unmatched peer
    # check reports failure to the host without acknowledging the peer.
    pair.call("lmp_slave_pair", FIRST, 130, 0, DATA, REQUEST, budget=100000)
    require(event(pair) == bytes([54, 7, 5])+PEER and pop(pair, link) is None,
            "Reject unmatched peer check")
    return pair.results()


@pytest.mark.sdk
def test_confirmation(elf, app):
    pair, link = setup(elf, app)
    for command, opcode, extended, flags, failed, rejected in (
        (0, 0, 0, b"\0\0", False, False),
        (0x42c, 0, 0, b"s\0", False, False),
        (0x42d, 0, 0, b"f\0", False, False),
        (0, 254, 27, b"\0f", False, False),
        (0x42c, 254, 27, b"sf", True, False),
        (0x42d, 254, 27, b"ff", True, False),
        (0, 130, 0, b"\0s", False, False),
        (0x42d, 130, 0, b"fs", True, True),
    ):
        for cpu in pair.both:
            cpu.write(classic("stage"), "BBB", 6, 74, 1)
            cpu.write(REQUEST, "I", command)
            cpu.store(pairing("local_confirm"), bytes(2))
        pair.call("lmp_slave_pair", FIRST, opcode, extended, DATA, REQUEST,
                  budget=30000)
        require(pair.factory.load(pairing("local_confirm"), 2) == flags,
                "Local and peer confirmation")
        expected = bytes((54, 7, 5))+PEER if failed else None
        require(event(pair) == expected, "Wait for both parties before reporting failure")
        expected = bytes((8, 64, 5)) if rejected else None
        require(pop(pair, link) == expected, "Local rejection waits for the peer")

    # The initiator rejects an unmatched number or peer check. Explicit
    # refusal by the local user additionally detaches the ACL link.
    for step, opcode, command, rejected in ((71, 128, 0, 64), (77, 130, 0, 65), (74, 0, 0x42d, 64)):
        for cpu in pair.both:
            cpu.store(PAIR, bytes(size("PairingState")))
            cpu.write(classic("stage"), "BBB", 5, step, 1)
            cpu.store(DATA + field("ReceivePacket.data") + 1, bytes(range(16)))
            cpu.write(REQUEST, "I", command)
        pair.call("lmp_master_pair", FIRST, opcode, 0, DATA, REQUEST, budget=100000)
        require(pop(pair, link) == bytes([8, rejected, 5]), "Initiator rejects pairing")
        expected = bytes([15, 5]) if command else None
        require(pop(pair, link) == expected, "Detach only on local refusal")
    require(pair.factory.load(pairing("local_confirm"), 1) == b"f", "Remember the local refusal")
    return pair.results()


@pytest.mark.sdk
def test_passkey_reply(elf, app):
    pair, link = setup(elf, app)
    for cpu in pair.both:
        cpu.store(PAIR, bytes(size("PairingState")))
        cpu.write(pairing("protocol"), "B", 2)
        cpu.write(classic("stage"), "BBB", 6, 73, 1)
        cpu.write(REQUEST, "I", 0)
    # Only the first commitment asks the host for a passkey.
    pair.call("lmp_slave_pair", FIRST, 126, 0, DATA, REQUEST)
    require(event(pair) == bytes([52, 6])+PEER and pop(pair, link) is None, "Request host passkey")
    require(pair.factory.read(classic("step"), "B") == (75,), "Wait for the host reply")
    for cpu in pair.both:
        cpu.write(REQUEST, "II", 0xc60, 3)
        cpu.regs[RANDOM] = RANDOM_WORD
    pair.call("lmp_slave_pair", FIRST, 0, 0, DATA, REQUEST)
    require(pop(pair, link) == bytes([254, 30, 3]), "Forward keypress notification")
    for cpu in pair.both:
        cpu.write(REQUEST, "II", 0x42e, 987654)
    pair.call("lmp_slave_pair", FIRST, 0, 0, DATA, REQUEST, budget=100000)
    require(pair.factory.read(pairing("passkey"), "I") == (987654,), "Four-byte host passkey")
    require(pair.factory.read(classic("step"), "B") == (71,), "Await peer number")
    require(pop(pair, link) == bytes([126])+pair.factory.load(pairing("local_commitment"), 16),
            "Local commitment")
    # On a later round, use the already recorded reply and answer the
    # peer without another host request.
    for cpu in pair.both:
        cpu.write(classic("step"), "B", 73)
        cpu.write(pairing("passkey_bit"), "B", 7)
        cpu.write(REQUEST, "I", 0)
    pair.call("lmp_slave_pair", FIRST, 126, 0, DATA, REQUEST, budget=100000)
    require(event(pair) is None and pair.factory.read(classic("step"), "B") == (71,),
            "Resume pairing")
    require(pop(pair, link) == bytes([126])+pair.factory.load(pairing("local_commitment"), 16),
            "Later commitment")

    # Finish this round with a matching commitment from the peer.
    for cpu in pair.both:
        cpu.store(DATA + field("ReceivePacket.data") + 1, bytes(range(16)))
        cpu.write(DATA, "B", 0x80 | ((987654 >> 7) & 1))
    pair.call("f1_function", pairing("remote_key"), pairing("local_key"),
              DATA + field("ReceivePacket.data") + 1, DATA,
              pairing("remote_commitment"),
              budget=50000)
    pair.call("lmp_slave_pair", FIRST, 128, 0, DATA, REQUEST, budget=100000)
    require(pop(pair, link) == bytes([6, 64]), "Accept matching peer number")
    require(pop(pair, link) == bytes([128])+pair.factory.load(pairing("local_random"), 16),
            "Send local number")
    require(event(pair) is None and pair.factory.read(pairing("passkey_bit"), "B") == (8,),
            "Round accepted")
    require(pair.factory.read(classic("step"), "B") == (73,), "Wait for the next commitment")
    return pair.results()


@pytest.mark.sdk
def test_fragment_owner(elf, app):
    pair, _ = setup(elf, app)
    replacement = PAIR+256
    pair.windows += ((replacement, size("PairingState")),)
    for role in ("lmp_master_pair", "lmp_slave_pair"):
        for cpu in pair.both:
            cpu.write(classic("pairing"), "I", PAIR)
            cpu.write(classic("phase"), "BB", 5 if role == "lmp_master_pair" else 6, 70)
            cpu.write(pairing("local_key_size"), "B", 16)
            cpu.write(replacement + field("PairingState.local_key_size"), "B", 0)
            cpu.write(replacement + field("PairingState.length"), "B", 48)

            def submit(connection, fields, opcode, payload, machine=cpu):
                machine.events.append(("fragment", connection, opcode, payload))
                machine.write(connection + field("LmpConnection.pairing"), "I", replacement)

            cpu.hook(cpu.symbols["lmp_response"], submit)
        pair.call(role, FIRST, 6, 124, DATA, REQUEST)
        for cpu in pair.both:
            require(("fragment", FIRST, 124, pairing("local_key[16]")) in cpu.events,
                    "Submit from original owner")
            require(cpu.read(pairing("local_key_size"), "B") == (16,),
                    "Leave previous progress intact")
            require(cpu.read(replacement + field("PairingState.local_key_size"), "B") == (16,),
                    "Advance current owner")
            require(cpu.read(classic("step"), "B") == (70,), "More fragments to follow")
    return pair.results()
