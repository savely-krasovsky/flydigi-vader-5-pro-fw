"""BR/EDR Secure Simple Pairing on an allocated ACL link."""

from itertools import product

from diff_discovery import DATA, PEER, RANDOM, DiscoveryPort, event
from diff_kernel import KernelPair
from diff_lmp_legacy import RANDOM_WORD, REQUEST
from diff_lmp_release import connected
from diff_sniff import FIRST, pop
from machine import Machine, require

PAIR = 0x19100


class PairingPort(Machine):
    ordered_windows = ((PAIR, 4), (PAIR+108, 4), (PAIR+196, 4))


def compare(elf, app):
    pair = KernelPair(elf, app, ((PAIR-4, 216),), PairingPort)
    for local, remote, flags, oob in product(range(5), range(5), range(4), range(4)):
        # The unsupported extended capability with no mutual OOB
        # information would enter the firmware's assertion loop.
        if flags and 4 in (local, remote) and not {2, 3}.intersection((local, remote)) and oob != 3:
            continue
        for cpu in pair.both:
            cpu.write(PAIR, "BBB", local, oob & 1, flags & 1)
            cpu.write(PAIR+108, "BBB", remote, oob >> 1, flags >> 1)
            cpu.write(PAIR+196, "BB", 0xff, 9)
        pair.call("lmp_select_protocol", 0x1E1DD84, PAIR)
        protocol, bit = pair.factory.read(PAIR+196, "BB")
        if not flags or 3 in (local, remote) or max(local, remote) < 2:
            require((protocol, bit) == (0, 0), "Confirmation")
        elif 2 in (local, remote):
            require((protocol, bit) == (2, 9), "Passkey entry")
        else:
            require((protocol, bit) == (1, 9), "Out of band")
    return pair.results()


class PairingLink(DiscoveryPort):
    # Observe the link flags, context owner, fragment counts and pairing phase.
    ordered_windows = ((FIRST+76, 4), (FIRST+136, 4), (PAIR, 4), (PAIR+108, 4), (PAIR+192, 8), (REQUEST, 8))


def setup(elf, app):
    pair, link = connected(elf, app, PairingLink)
    pair.windows += ((PAIR-4, 216),)
    for cpu in pair.both:
        cpu.write(FIRST+136, "I", PAIR)
        cpu.regs[RANDOM] = RANDOM_WORD
    return pair, link


def compare_key(elf, app):
    pair, link = setup(elf, app)
    pair.call("lmp_prepare_public_key", 0x1E1DEC0, FIRST, budget=20000000)
    require(pair.factory.read(PAIR+192, "BBB") == (1, 1, 48), "Encapsulated header")
    for offset in (0, 16, 32):
        for cpu in pair.both:
            cpu.store(DATA, cpu.load(PAIR+4+offset, 16))
        pair.call("lmp_receive_public_key", 0x1E1CFAA, FIRST, DATA, budget=20000000)
        require(pop(pair, link) == bytes([6, 62]), "Accept public key fragment")
        require(pair.factory.read(PAIR+111, "B") == (offset+16,), "Received key length")
        require(any(pair.factory.load(PAIR+84, 24)) == (offset == 32), "Complete key")
    return pair.results()


def compare_checks(elf, app):
    pair, link = setup(elf, app)
    local_address = 0x4DCB
    for method in range(3):
        for cpu in pair.both:
            cpu.store(PAIR, bytes(range(208)))
            cpu.write(PAIR+196, "BB", method, 0)
            cpu.write(PAIR+200, "I", 123456)
            cpu.write(DATA, "I", 123456 if method == 2 else 0)
            cpu.store(DATA+4, bytes(12))
            cpu.store(DATA+16, cpu.load(PAIR+108, 3))
        pair.call("lmp_local_check", 0x1E1DF0E, FIRST, DATA+32, budget=50000)
        output = pair.factory.load(DATA+32, 16)
        pair.call("lmp_accept_check", 0x1E1DF7A, FIRST, budget=50000)
        require(pop(pair, link) == bytes([6, 65]), "Accept peer check")
        require(pop(pair, link) == b"\x82"+output, "Local check response")
        pair.call("lmp_request_check", 0x1E1E9AC, FIRST, budget=50000)
        require(pop(pair, link) == b"\x82"+output, "Local check request")
        pair.call("f3_function", 0x1E2E036, PAIR+84, PAIR+160, PAIR+52, DATA, DATA+16,
                  link+187, local_address, DATA+48, budget=50000)
        for valid in (1, 0):
            for cpu in pair.both:
                cpu.write(FIRST+78, "H", 0x1004)
            if not valid:
                for cpu in pair.both:
                    cpu.write(DATA+48, "B", cpu.read(DATA+48, "B")[0] ^ 1)
            result = pair.call("lmp_verify_check", 0x1E1DFAA, FIRST, DATA+48, result=True,
                               budget=50000)
            require(pair.factory.read(FIRST+78, "H") == (0x3004,), "Check received flag")
            require(result == valid, "Verify peer check")
    return pair.results()


def compare_numbers(elf, app):
    pair, link = setup(elf, app)
    code = 123456
    for cpu in pair.both:
        cpu.store(PAIR+4, bytes(range(188)))
        cpu.write(PAIR+196, "BB", 0, 0)
        cpu.write(PAIR+200, "I", code)
    pair.call("lmp_verify_number", 0x1E1E9CE, FIRST, result=True, budget=50000)
    require(pop(pair, link) == bytes([8, 64, 5]), "Incorrect confirmation")
    for bit in range(-1, 20):
        for cpu in pair.both:
            if bit == 0:
                cpu.write(PAIR+196, "B", 2)
            cpu.write(DATA, "B", 0 if bit < 0 else 0x80 | ((code >> bit) & 1))
        pair.call("f1_function", 0x1E2DED4, PAIR+112, PAIR+4, PAIR+160, DATA, PAIR+176,
                  budget=50000)
        action = pair.call("lmp_verify_number", 0x1E1E9CE, FIRST, result=True, budget=100000)
        require(pop(pair, link) == bytes([6, 64]), "Accept peer number")
        if bit < 0:
            require(action == 3 and event(pair)[:8] == b"\x33\x0a"+PEER, "Confirm with host")
        elif bit < 19:
            require(action == 2 and pop(pair, link) == b"\x7e"+pair.factory.load(PAIR+68, 16),
                    "Next passkey bit")
        else:
            require(action == 1 and pop(pair, link)[0] == 0x82, "Start DHKey check")
            require(pair.factory.read(PAIR+197, "B") == (0,), "Round reset")
    return pair.results()


def compare_responder(elf, app):
    pair, link = setup(elf, app)
    for bit in (0, 7, 19):
        for cpu in pair.both:
            cpu.store(PAIR, bytes(208))
            cpu.write(PAIR+196, "BB", 2, bit)
            cpu.write(FIRST+40, "BBB", 6, 71, 1)
            cpu.store(DATA+33, bytes(range(16)))
            cpu.write(REQUEST, "I", 0)
        pair.call("lmp_slave_pair", 0x1E27AF2, FIRST, 128, 0, DATA, REQUEST, budget=100000)
        require(pop(pair, link) == bytes([8, 64, 5]), "Reject unmatched confirmation")
        require(event(pair) == bytes([54, 7, 5])+PEER, "Failed pairing event")
        require(pair.factory.read(PAIR+197, "B") == (bit+1,), "Round counted on rejection")
        step = 77 if bit == 19 else 73
        require(pair.factory.read(FIRST+40, "BB") == (6, step), "Advance after rejection")
    # The last round advanced to the check phase. An unmatched peer
    # check reports failure to the host without acknowledging the peer.
    pair.call("lmp_slave_pair", 0x1E27AF2, FIRST, 130, 0, DATA, REQUEST, budget=100000)
    require(event(pair) == bytes([54, 7, 5])+PEER and pop(pair, link) is None,
            "Reject unmatched peer check")
    return pair.results()


def compare_confirmation(elf, app):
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
            cpu.write(FIRST+40, "BBB", 6, 74, 1)
            cpu.write(REQUEST, "I", command)
            cpu.store(PAIR+198, bytes(2))
        pair.call("lmp_slave_pair", 0x1E27AF2, FIRST, opcode, extended, DATA, REQUEST,
                  budget=30000)
        require(pair.factory.load(PAIR+198, 2) == flags, "Local and peer confirmation")
        expected = bytes((54, 7, 5))+PEER if failed else None
        require(event(pair) == expected, "Wait for both parties before reporting failure")
        expected = bytes((8, 64, 5)) if rejected else None
        require(pop(pair, link) == expected, "Local rejection waits for the peer")

    # The initiator rejects an unmatched number or peer check. Explicit
    # refusal by the local user additionally detaches the ACL link.
    for step, opcode, command, rejected in ((71, 128, 0, 64), (77, 130, 0, 65), (74, 0, 0x42d, 64)):
        for cpu in pair.both:
            cpu.store(PAIR, bytes(208))
            cpu.write(FIRST+40, "BBB", 5, step, 1)
            cpu.store(DATA+33, bytes(range(16)))
            cpu.write(REQUEST, "I", command)
        pair.call("lmp_master_pair", 0x1E2848A, FIRST, opcode, 0, DATA, REQUEST, budget=100000)
        require(pop(pair, link) == bytes([8, rejected, 5]), "Initiator rejects pairing")
        expected = bytes([15, 5]) if command else None
        require(pop(pair, link) == expected, "Detach only on local refusal")
    require(pair.factory.load(PAIR+198, 1) == b"f", "Remember the local refusal")
    return pair.results()


def compare_passkey_reply(elf, app):
    pair, link = setup(elf, app)
    for cpu in pair.both:
        cpu.store(PAIR, bytes(208))
        cpu.write(PAIR+196, "B", 2)
        cpu.write(FIRST+40, "BBB", 6, 73, 1)
        cpu.write(REQUEST, "I", 0)
    # Only the first commitment asks the host for a passkey.
    pair.call("lmp_slave_pair", 0x1E27AF2, FIRST, 126, 0, DATA, REQUEST)
    require(event(pair) == bytes([52, 6])+PEER and pop(pair, link) is None, "Request host passkey")
    require(pair.factory.read(FIRST+41, "B") == (75,), "Wait for the host reply")
    for cpu in pair.both:
        cpu.write(REQUEST, "II", 0xc60, 3)
        cpu.regs[RANDOM] = RANDOM_WORD
    pair.call("lmp_slave_pair", 0x1E27AF2, FIRST, 0, 0, DATA, REQUEST)
    require(pop(pair, link) == bytes([254, 30, 3]), "Forward keypress notification")
    for cpu in pair.both:
        cpu.write(REQUEST, "II", 0x42e, 987654)
    pair.call("lmp_slave_pair", 0x1E27AF2, FIRST, 0, 0, DATA, REQUEST, budget=100000)
    require(pair.factory.read(PAIR+200, "I") == (987654,), "Four-byte host passkey")
    require(pair.factory.read(FIRST+41, "B") == (71,), "Await peer number")
    require(pop(pair, link) == bytes([126])+pair.factory.load(PAIR+68, 16), "Local commitment")
    # On a later round, use the already recorded reply and answer the
    # peer without another host request.
    for cpu in pair.both:
        cpu.write(FIRST+41, "B", 73)
        cpu.write(PAIR+197, "B", 7)
        cpu.write(REQUEST, "I", 0)
    pair.call("lmp_slave_pair", 0x1E27AF2, FIRST, 126, 0, DATA, REQUEST, budget=100000)
    require(event(pair) is None and pair.factory.read(FIRST+41, "B") == (71,), "Resume pairing")
    require(pop(pair, link) == bytes([126])+pair.factory.load(PAIR+68, 16), "Later commitment")

    # Finish this round with a matching commitment from the peer.
    for cpu in pair.both:
        cpu.store(DATA+33, bytes(range(16)))
        cpu.write(DATA, "B", 0x80 | ((987654 >> 7) & 1))
    pair.call("f1_function", 0x1E2DED4, PAIR+112, PAIR+4, DATA+33, DATA, PAIR+176,
              budget=50000)
    pair.call("lmp_slave_pair", 0x1E27AF2, FIRST, 128, 0, DATA, REQUEST, budget=100000)
    require(pop(pair, link) == bytes([6, 64]), "Accept matching peer number")
    require(pop(pair, link) == bytes([128])+pair.factory.load(PAIR+52, 16), "Send local number")
    require(event(pair) is None and pair.factory.read(PAIR+197, "B") == (8,), "Round accepted")
    require(pair.factory.read(FIRST+41, "B") == (73,), "Wait for the next commitment")
    return pair.results()


def compare_fragment_owner(elf, app):
    pair, _ = setup(elf, app)
    replacement = PAIR+256
    pair.windows += ((replacement, 208),)
    for role, start in (("lmp_master_pair", 0x1E2848A), ("lmp_slave_pair", 0x1E27AF2)):
        for cpu in pair.both:
            cpu.write(FIRST+136, "I", PAIR)
            cpu.write(FIRST+40, "BB", 5 if role == "lmp_master_pair" else 6, 70)
            cpu.write(PAIR+3, "B", 16)
            cpu.write(replacement+3, "B", 0)
            cpu.write(replacement+194, "B", 48)

            def submit(connection, fields, opcode, payload, machine=cpu):
                machine.events.append(("fragment", connection, opcode, payload))
                machine.write(connection+136, "I", replacement)

            cpu.hook(cpu.symbols.get("lmp_response", 0x1E1CCBA), submit)
        pair.call(role, start, FIRST, 6, 124, DATA, REQUEST)
        for cpu in pair.both:
            require(("fragment", FIRST, 124, PAIR+20) in cpu.events, "Submit from original owner")
            require(cpu.read(PAIR+3, "B") == (16,), "Leave previous progress intact")
            require(cpu.read(replacement+3, "B") == (16,), "Advance current owner")
            require(cpu.read(FIRST+41, "B") == (70,), "More fragments to follow")
    return pair.results()
