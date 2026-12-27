"""Incoming Classic links from the radio event to HCI authentication and encryption."""

from struct import pack

from diff_discovery import DATA, PEER, RANDOM, DiscoveryPort, event, intervals, setup
from diff_lmp_event import notify
from diff_lmp_legacy import RANDOM_WORD, REQUEST, process
from diff_lmp_release import connected
from diff_radio_link import open_link
from diff_sniff import FIRST, pop
from events import prepare_events, take_event
from machine import require

BLOCK = bytes(range(16))


class RoleDispatchPort(DiscoveryPort):
    ordered_windows = ((FIRST+40, 4), (FIRST+76, 4), (REQUEST, 24))


def compare_roles(elf, app):
    pair, _ = connected(elf, app, RoleDispatchPort)
    for role, handler, step in ((0, 0x1E1EAE0, 2), (1, 0x1E1E152, 64)):
        for cpu in pair.both:
            cpu.write(FIRST+140, "I", handler)
            cpu.write(FIRST+40, "BBB", 10, 0, role)
        for command in (0, 0x409, 0x40a, 0x428):
            require(process(pair, command=command) == (10, 0), "No host word needed while idle")

        # Both role handlers borrow this word. A packet decoder can
        # publish an authentication request before the current step runs.
        for cpu in pair.both:
            def decode(connection, packet, opcode, extended, machine=cpu):
                require((connection, packet) == (FIRST, DATA), "Role packet decoder")
                machine.write(REQUEST, "I", 0x411)

            cpu.write(FIRST+40, "BBB", 0, step, role)
            cpu.write(FIRST+78, "H", 0)
            cpu.hook(cpu.symbols.get("lmp_decode", 0x1E1D04E), decode)
        require(process(pair, b"\0") == (0, 26 if role else 2), "Read command after decoding")
        require(pair.factory.read(FIRST+79, "B") == (1,), "Authentication requested")

    return pair.results()


def incoming(elf, app):
    pair = setup(elf, app)
    pair.windows += ((DATA, 128),)
    link = open_link(pair, 0, 1)
    for cpu in pair.both:
        cpu.regs[RANDOM] = RANDOM_WORD
        cpu.hook(cpu.symbols.get("task_delay", 0x1908),
                 lambda ticks, *_, m=cpu: m.events.append(("delay", ticks)))
    notify(pair, link, 1, 1)
    require(process(pair, b"\x66") == (0, 63), "Wait for host")
    require(event(pair) == b"\xf9\1\0", "Host connection request received")
    require(event(pair) == b"\x04\x0a"+PEER+bytes([0, 0, 0, 1]), "Incoming ACL")
    require(process(pair, command=0x409, parameters=pack("<I", 1)) == (0, 64), "Host accepts")
    require(pop(pair, link) == b"\x06\x33" and pop(pair, link) == b"\x63", "Accept and setup")
    return pair, link


def challenge(pair, link):
    require(process(pair, b"\x16"+BLOCK) == (2, 26), "Peer requests authentication")
    require(event(pair) == b"\x17\x06"+PEER, "Host link key request")
    require(pop(pair, link) is None, "Wait for host before replying")


def check_mode_handoff(pair):
    # Mode requests arriving during a role change can transfer the next
    # key-size exchange to the master. Other opcodes leave the role alone.
    for step, opcode, extended, role, stage, next_step in (
            (44, 30, 0, 0, 7, 40), (44, 30, 0, 1, 8, 46), (44, 28, 0, 0, 8, 44),
            (39, 6, 30, 1, 8, 46), (39, 8, 30, 1, 8, 39), (39, 6, 32, 1, 8, 39),
            (46, 32, 0, 1, 8, 52), (46, 30, 0, 1, 8, 46), (52, 32, 0, 1, 8, 52)):
        for cpu in pair.both:
            cpu.write(FIRST+40, "BBB", 8, step, role)
            cpu.write(FIRST+140, "I", 0x1E1E152)
        result = pair.call("lmp_slave_encrypt", 0x1E28032, FIRST, opcode, extended, result=True)
        require(pair.factory.read(FIRST+40, "BB") == (stage, next_step), "Mode transition")
        require(result == (2 if stage == 7 else 0), "Mode dispatch result")
        handler = 0x1E1EAE0 if stage == 7 else 0x1E1E152
        require(pair.factory.read(FIRST+140, "I") == (handler,), "Next link handler")


def compare(elf, app):
    pair, link = incoming(elf, app)
    challenge(pair, link)
    require(process(pair, command=0x40c) == (0, 64), "Wait for another method")
    require(pop(pair, link) == bytes([8, 11, 6]), "No stored key")
    require(process(pair, b"\x10"+BLOCK) == (4, 65), "Remote legacy pairing")
    require(event(pair) == b"\x16\x06"+PEER, "PIN request")
    check_mode_handoff(pair)
    return pair.results()


def enable(pair, link):
    require(intervals(pair) == [200], "Mode timeout")
    require(process(pair, b"\x1e\1") == (8, 46), "Mode received")
    require(pop(pair, link) == bytes([6, 15]), "Mode accepted")
    require(intervals(pair) == [], "Mode timeout cancelled")
    require(process(pair, b"\x20\x10") == (8, 52), "Key size received")
    require(pop(pair, link) == bytes([6, 16]), "Key size accepted")
    require(process(pair, b"\x22"+BLOCK) == (10, 0), "Start received")
    require(pop(pair, link) == bytes([6, 17]), "Start accepted")
    require(event(pair) == bytes.fromhex("08 04 00 3000 01"), "Encryption enabled")


def compare_local_challenge(elf, app):
    pair, link = incoming(elf, app)
    challenge(pair, link)
    require(process(pair, command=0x40d) == (2, 26), "Wait for a link key reply")
    flags, = pair.factory.read(FIRST+78, "H")
    for cpu in pair.both:
        cpu.write(FIRST+78, "H", flags | 0x402)
    require(process(pair, command=0x40b, parameters=BLOCK) == (2, 35), "Wait for local challenge")
    require(pair.factory.load(FIRST+58, len(BLOCK)) == BLOCK, "Stored key before challenge")
    require(pop(pair, link) == b"\x17"+pack("<I", RANDOM_WORD)*4, "Local request on slave link")
    require(event(pair) is None, "Local request takes precedence over key notification")
    return pair.results()


def compare_key(elf, app):
    pair, link = incoming(elf, app)
    challenge(pair, link)
    require(process(pair, command=0x40b, parameters=BLOCK) == (8, 44), "Stored key")
    require(pop(pair, link)[0] == 24, "Response")
    enable(pair, link)
    return pair.results()


def compare_pin(elf, app):
    pair, link = incoming(elf, app)
    challenge(pair, link)
    process(pair, command=0x40c)
    pop(pair, link)
    process(pair, b"\x10"+BLOCK)
    event(pair)
    require(process(pair, command=0x40d, parameters=pack("<I", 4)+b"1234") == (4, 33), "PIN")
    require(pop(pair, link) == bytes([6, 8]), "Initial value accepted")
    require(process(pair, b"\x12"+BLOCK) == (4, 36), "Combination keys")
    require(pop(pair, link)[0] == 18, "Combination reply")
    require(process(pair, b"\x16"+BLOCK) == (4, 35), "Mutual authentication")
    require(pop(pair, link)[0] == 24, "Response")
    require(pop(pair, link) == b"\x16"+pack("<I", RANDOM_WORD)*4, "Challenge")
    cipher, = pair.factory.read(FIRST+128, "I")
    pair.call("classic_authenticate", 0x1E2159C, link+187, cipher, FIRST+58, DATA+104, budget=50000)
    require(process(pair, b"\x18"+pair.factory.load(DATA+104, 4)) == (8, 44), "Both sides agreed")
    require(event(pair) == bytes([24, 23])+PEER+pair.factory.load(FIRST+58, 16)+b"\0", "New key")
    enable(pair, link)
    return pair.results()


def compare_voice(elf, app):
    pair, link = connected(elf, app)
    for cpu in pair.both:
        cpu.write(FIRST+40, "BBB", 10, 0, 1)
        cpu.write(FIRST+140, "I", 0x1E1E152)
        cpu.write(link+39, "B", 8)
        prepare_events(cpu)
    sco = bytes([86, 4, 2, 4, 6, 2, 2])
    esco = bytes([254, 12])+pack("<8BHHBB", 4, 7, 1, 2, 6, 2, 7, 7, 30, 30, 2, 0)
    for pdu, kind, state, reply in ((sco, 0, (13, 11), bytes([8, 43, 13])),
                                    (esco, 2, (14, 79), bytes([254, 2, 127, 12, 13]))):
        require(process(pair, pdu) == state, "Host decides")
        require(event(pair) == b"\4\x0a"+PEER+bytes([0, 0, 0, kind]), "Synchronous request")
        process(pair, command=0x40a, parameters=pack("<I", 13))
        require(pop(pair, link) == reply, "Reject synchronous link")
        require(pair.factory.read(FIRST+124, "I") == (0,), "Release parameters")
    for pdu, command, state, reply in ((sco, 0x409, (13, 82), bytes([6, 43])),
                                        (esco, 0x429, (14, 84), bytes([254, 1, 127, 12]))):
        process(pair, pdu)
        event(pair)
        require(process(pair, command=command) == state, "Accept synchronous link")
        require(pop(pair, link) == reply, "Synchronous acceptance")
        pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)
    for kind in (7, 12):
        parameters = pack("<8BHHBB", 4, 7, 1, 2, 6, 8, kind, 7, 30, 30, 2, 0)
        process(pair, b"\xfe\x0c"+parameters)
        event(pair)
        require(process(pair, command=0x429) == (14, 80), "Negotiate eSCO parameters")
        interval, length = (6, 30) if kind == 7 else (16, 80)
        adjusted = pack("<8BHHBB", 4, 7, 1, 2, interval, 2, kind, 7, length, length, 2, 1)
        require(pop(pair, link) == b"\xfe\x0c"+adjusted, "Reduced retransmission window")
        pair.call("lmp_esco_close", 0x1E1CD1E, FIRST, 0)
    for cpu in pair.both:
        for _ in range(4):
            require(take_event(cpu)[:3] == (16, 0x43545200, 1), "eSCO allocation")
        require(take_event(cpu) is None, "SCO sends no allocation event")
    return pair.results()
