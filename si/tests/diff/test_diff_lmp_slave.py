"""Incoming Classic links from the radio event to HCI authentication and encryption."""

from struct import pack

from addresses import at, field
from machine import require
from test_diff_discovery import DATA, PEER, RANDOM, DiscoveryPort, event, intervals, setup
from test_diff_lmp_event import notify
from test_diff_lmp_legacy import RANDOM_WORD, REQUEST, process
from test_diff_lmp_release import connected
from test_diff_lmp_role import advance
from test_diff_radio_link import open_link
from test_diff_sniff import FIRST, classic, pop

BLOCK = bytes(range(16))


def test_roles(elf, app):
    pair, _ = connected(elf, app, DiscoveryPort)
    for role, handler, step in ((0, pair.address("lmp_master"), 2),
                                (1, pair.address("lmp_slave"), 64)):
        for cpu, target in zip(pair.both, handler, strict=True):
            cpu.write(classic("role_handler"), "I", target)
            cpu.write(classic("stage"), "BBB", 10, 0, role)
        for command in (0, 0x409, 0x40a, 0x428):
            require(process(pair, command=command) == (10, 0), "No host word needed while idle")

        # Both role handlers borrow this word. A packet decoder can
        # publish an authentication request before the current step runs.
        for cpu in pair.both:
            def decode(connection, packet, opcode, extended, machine=cpu):
                require((connection, packet) == (machine.at(FIRST), DATA), "Role packet decoder")
                machine.write(REQUEST, "I", 0x411)

            cpu.write(classic("stage"), "BBB", 0, step, role)
            cpu.write(classic("encryption_status"), "H", 0)
            cpu.hook(cpu.symbols["lmp_decode"], decode)
        require(process(pair, b"\0") == (0, 26 if role else 2), "Read command after decoding")
        require(pair.factory.read(classic("encryption_flags"), "B") == (1,),
                "Authentication requested")

    return pair.results()


def incoming(elf, app):
    pair = setup(elf, app, DiscoveryPort)
    pair.windows += ((DATA, 128),)
    link = open_link(pair, 0, 1)
    for cpu in pair.both:
        cpu.regs[RANDOM] = RANDOM_WORD
        cpu.hook(cpu.symbols["os_time_dly"],
                 lambda ticks, *_, m=cpu: m.events.append(("delay", ticks)))
    notify(pair, link, 1, 1)
    require(process(pair, b"\x66") == (0, 63), "Wait for host")
    require(event(pair) == b"\xf9\1\0", "Host connection request received")
    require(event(pair) == b"\x04\x0a"+PEER+bytes([0, 0, 0, 1]), "Incoming ACL")
    require(process(pair, command=0x409, parameters=pack("<I", 1)) == (0, 64), "Host accepts")
    require(pop(pair, link) == b"\x06\x33" and pop(pair, link) == b"\x63", "Accept and setup")
    require(pop(pair, link) is None, "No AFH or name request after setup complete")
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
            cpu.write(classic("stage"), "BBB", 8, step, role)
            cpu.write(classic("role_handler"), "I", cpu.symbols["lmp_slave"])
        result = pair.call("lmp_slave_encrypt", FIRST, opcode, extended, result=True)
        require(pair.factory.read(classic("phase"), "BB") == (stage, next_step), "Mode transition")
        require(result == (2 if stage == 7 else 0), "Mode dispatch result")
        handler = at("lmp_master") if stage == 7 else at("lmp_slave")
        require(pair.factory.read(classic("role_handler"), "I") == (handler,), "Next link handler")


def test_lmp_slave(elf, app):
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


def test_host_request(elf, app):
    pair, link = incoming(elf, app)
    require(process(pair, command=0x411) == (0, 26), "Wait for the local host")
    require(event(pair) == bytes((23, 6))+PEER, "Request the stored key for this peer")
    require(process(pair, command=0x408) == (0, 26), "Ignore an unrelated host command")
    require(process(pair, command=0x40b, parameters=BLOCK) == (1, 35),
            "An incoming link may initiate its own challenge")
    require(pair.factory.load(classic("link_key"), len(BLOCK)) == BLOCK, "Stored key from the host")
    require(pop(pair, link) == bytes((23,))+pack("<I", RANDOM_WORD)*4, "Responder transaction")
    require(process(pair) == (1, 35) and pop(pair, link) is None,
            "Keep waiting without repeating the request")
    return pair.results()


def pending_local_challenge(elf, app):
    pair, link = incoming(elf, app)
    challenge(pair, link)
    require(process(pair, command=0x40d) == (2, 26), "Wait for a link key reply")
    flags, = pair.factory.read(classic("encryption_status"), "H")
    for cpu in pair.both:
        cpu.write(classic("encryption_status"), "H", flags | 0x402)
    require(process(pair, command=0x40b, parameters=BLOCK) == (2, 35), "Wait for local challenge")
    require(pair.factory.load(classic("link_key"), len(BLOCK)) == BLOCK,
            "Stored key before challenge")
    require(pop(pair, link) == b"\x17"+pack("<I", RANDOM_WORD)*4, "Local request on slave link")
    require(event(pair) is None, "Local request takes precedence over key notification")
    require(process(pair) == (2, 35), "Still waiting for a reply")
    require(pair.factory.read(classic("cipher"), "I")[0], "Keep response workspace while waiting")
    return pair, link


def test_pending_challenge(elf, app):
    pair, _ = pending_local_challenge(elf, app)
    return pair.results()


def test_local_challenge(elf, app):
    pair, link = pending_local_challenge(elf, app)
    process(pair, bytes([24, 7, 1, 3, 4]))
    require(event(pair) == bytes.fromhex("06 03 05 3000"), "Report failed authentication")
    require(pair.factory.read(classic("cipher"), "I") == (0,), "Release workspace on rejection")
    require(pop(pair, link) is None, "Do not negotiate encryption after rejection")
    counts, covered = pair.results()

    # After simple pairing the peers challenge each other. A failed
    # response at this stage also requires a detach from the responder.
    pair, link = incoming(elf, app)
    for cpu in pair.both:
        cpu.write(classic("phase"), "BB", 12, 36)
        cpu.store(classic("link_key"), BLOCK)
    require(process(pair, b"\x16"+BLOCK) == (12, 35), "Wait for mutual authentication")
    require(pop(pair, link)[0] == 24, "Respond to the peer challenge")
    require(pop(pair, link) == b"\x16"+pack("<I", RANDOM_WORD)*4, "Challenge in peer transaction")
    process(pair, bytes([24, 7, 1, 3, 4]))
    require(event(pair) == bytes.fromhex("06 03 05 3000"), "Report failed mutual authentication")
    require(pop(pair, link) == bytes([15, 5]), "Detach with authentication failure")
    calls, reached = pair.results()
    return counts + calls, covered | reached


def test_key(elf, app):
    pair, link = incoming(elf, app)
    challenge(pair, link)
    require(process(pair, command=0x40b, parameters=BLOCK) == (8, 44), "Stored key")
    require(pop(pair, link)[0] == 24, "Response")
    enable(pair, link)
    return pair.results()


def test_pin(elf, app):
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
    cipher = pair.read_pointer(classic("cipher"))
    pair.call("function_E1", link + field("RadioLink.address"), cipher, classic("link_key"),
              DATA+104, budget=50000)
    require(process(pair, b"\x18"+pair.factory.load(DATA+104, 4)) == (8, 44), "Both sides agreed")
    require(event(pair) == bytes([24, 23])+PEER+pair.factory.load(classic("link_key"), 16)+b"\0",
            "New key")
    enable(pair, link)
    return pair.results()


def test_establishment(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(classic("stage"), "4B", 0, 62, 1, 0)
        cpu.write(classic("role_handler"), "I", cpu.symbols["lmp_slave"])
        cpu.write(link + field("RadioLink.link_flags"), "B", 8)
    require(process(pair, bytes((6, 45))) == (0, 62), "Unrelated acceptance")
    require(process(pair, bytes((6, 51))) == (0, 64), "Host connection accepted by peer")
    require(event(pair) == bytes((249, 1, 0)), "Host notified of acceptance")
    require(pop(pair, link) is None, "No additional request")

    for cpu in pair.both:
        cpu.write(classic("step"), "B", 62)
        cpu.write(classic("state"), "I", 0)
    require(process(pair, bytes((102,))) == (0, 63), "Host connection requested by peer")
    require(event(pair) == bytes((249, 1, 0)), "Connection request notification")
    require(event(pair) == b"\x04\x0a"+PEER+bytes((0, 0, 0, 1)), "Incoming ACL link")
    require(process(pair, command=0x409, parameters=pack("<I", 0)) == (0, 60),
            "Host requests a role switch before acceptance")
    require(pop(pair, link) ==
            bytes((105, 0xf2, 4))+pair.factory.load(at("hci_info", "address"), 6),
            "Slot offset followed by the local address")
    require(pop(pair, link) == bytes((39,))+pack("<I", 250), "Switch instant")
    require(pop(pair, link) is None, "No early acceptance")
    return pair.results()


def test_connected(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(classic("stage"), "4B", 10, 0, 1, 0)
        cpu.write(classic("role_handler"), "I", cpu.symbols["lmp_slave"])
        cpu.write(link + field("RadioLink.link_flags"), "B", 8)
    # The connected handler checks byte two directly, unlike the common
    # decoder which reads the rejected extended opcode from byte three.
    for packet, step in (([254, 1, 127, 12], 0), ([254, 2, 127, 12, 13], 0),
                         ([254, 2, 12, 12, 13], 85)):
        require(process(pair, bytes(packet)) == (10, step), "Extended rejection in ACL mode")
        require(pop(pair, link) is None and event(pair) is None, "No teardown without voice")

    class UnexpectedStage(Exception):
        pass

    def stop(*_):
        raise UnexpectedStage

    for cpu in pair.both:
        cpu.write(classic("phase"), "BB", 7, 44)
    require(process(pair) == (7, 44), "Local mode handler waits for a host command")

    def expect_assertion(stage, step, command, expected, packet=b""):
        for cpu in pair.both:
            cpu.write(classic("phase"), "BB", stage, step)
            cpu.write(REQUEST, "I", command)
            if packet:
                cpu.write(DATA + field("ReceivePacket.length"), "H", len(packet))
                cpu.store(DATA + field("ReceivePacket.data"), packet)
            cpu.hook(cpu.symbols["cpu_assert_debug"], stop)
            try:
                cpu.call(cpu.symbols["lmp_slave"], FIRST,
                         DATA if packet else 0, REQUEST)
            except UnexpectedStage:
                continue
            raise AssertionError("Unexpected incoming link stage did not assert")
        pair.check("Incoming role assertion")
        require(pair.factory.read(classic("phase"), "BB") == expected, "Published role and step")

    expect_assertion(0xff, 0, 0, (0xff, 0))
    # The incoming dispatcher has no case for the local PIN, local SSP
    # or key-change stages. Check the state at the assertion boundary.
    for supported, state in ((0, (3, 29)), (1, (5, 27))):
        for cpu in pair.both:
            cpu.write(at("hci_info", "features[0][6]"), "B", 8)
            cpu.write(at("hci_info", "features[1]"), "B", 1)
            cpu.write(classic("features[6]"), "B", 8)
            cpu.write(classic("extended_features[0]"), "B", supported)
        expect_assertion(0, 26, 0x40c, state)
    expect_assertion(10, 0, 0, (11, 32), bytes((18,))+BLOCK)
    return pair.results()


def test_switch(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)

    def expect(stage, step, opcode=0, extended=0):
        state = advance(pair, opcode, extended, slave=True)
        require(state == (stage, step), f"Incoming switch {opcode}/{extended}: {state}")

    def configure(step, status):
        for cpu in pair.both:
            cpu.write(classic("stage"), "4B", 9 if step else 10, step, 1, not step)
            cpu.write(classic("encryption_status"), "H", status)

    def switch_packets():
        offset = pop(pair, link)
        require(len(offset) == 9 and offset[0] == 105, "Send slot offset before switching")
        require(pop(pair, link)[0] == 39, "Request role switch from the responding side")

    configure(0, 0x1004)
    expect(9, 48)
    require(pair.factory.read(classic("encryption_status"), "H") == (0x1044,),
            "Mark restart without losing resume")
    require(pop(pair, link) == bytes((255, 23)), "Request a pause")
    expect(9, 48, 6, 34)
    expect(9, 60, 36)
    switch_packets()
    # Both the response type and the referenced opcode must match.
    expect(9, 60, 6, 36)
    expect(9, 60, 8, 36)
    expect(9, 60, 36, 38)
    require(pop(pair, link) is None, "Unrelated responses leave the switch pending")
    expect(10, 0, 8, 38)
    require(pair.factory.read(classic("encryption_status"), "H") == (0x44,),
            "Clear pending resume on rejection")
    require(pop(pair, link) == bytes((254, 24)), "Resume after rejection")

    configure(58, 4)
    expect(9, 60)
    switch_packets()
    expect(9, 43, 6, 38)
    configure(52, 4)
    expect(9, 52, 36)
    expect(10, 0, 34)
    require(event(pair) == bytes.fromhex("08 04 00 0800 01"), "Encryption enabled")

    configure(0, 0)
    expect(9, 59)
    require(pop(pair, link)[0] == 39, "Switch without a pause")
    return pair.results()
