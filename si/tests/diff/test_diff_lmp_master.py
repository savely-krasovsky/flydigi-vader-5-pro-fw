"""Outgoing BR/EDR negotiation, authentication requests and encrypted role changes."""

from addresses import at, field
from machine import require
from test_diff_discovery import DATA, PEER, RANDOM, DiscoveryPort, event, intervals, setup
from test_diff_lmp_event import notify
from test_diff_lmp_release import IDLE, connected
from test_diff_lmp_role import advance
from test_diff_radio_link import open_link
from test_diff_sniff import FIRST, classic, pop


def test_lmp_master(elf, app):
    pair = setup(elf, app, DiscoveryPort)
    link = open_link(pair, 0, 0)
    notify(pair, link, 1)
    require(pair.factory.read(classic("role_handler"), "I") == (at("lmp_master"),),
            "Outgoing link handler")
    require(intervals(pair) == [5000], "Link timeout")
    require(pop(pair, link) == b"\x4e" + pair.factory.load(at("hci_info", "features"), 8),
            "First feature request")
    # The timing reply may arrive immediately, after an unrelated packet,
    # on the last pass or never. No pass sends a second request.
    for features, waits, reply in ((0, (), 96), (1, (76,), 96), (2, (0, 0), 96), (3, (0, 0), 0)):
        for cpu in pair.both:
            cpu.write(classic("phase"), "BB", 0, 2)
            cpu.write(classic("encryption_status"), "HI", 0, 1)
            cpu.write(classic("features[0]"), "B", features)
            cpu.write(classic("features[7]"), "B", (features & 1) << 7)
            cpu.write(at("classic_device", "drift"), "BB", 80, 12)
        require(advance(pair, 76, command=0x411) == (0, 2), "Early authentication")
        require(advance(pair, 80) == (0, 4), "Version requested")
        require(pop(pair, link)[0] == 74, "Version request")
        state = advance(pair, 76)
        if features & 1:
            require(state == (0, 6), "Extended features requested")
            require(pop(pair, link) ==
                    bytes([254, 3, 1, 1])+pair.factory.load(at("hci_info", "features[1]"), 8),
                    "Feature page one")
            state = advance(pair, 254, 4)
        require(state == (0, 11) and pop(pair, link) == b"\x66", "Host connection request")
        require(advance(pair, 8, 102) == (0, 11), "Connection rejected")
        require(advance(pair, 6, 102) == (0, 15), "Connection accepted")
        require(pop(pair, link) == bytes([254, 11, 1]), "Packet table request")
        require(advance(pair, 254, 1, 11) == (0, 19), "Table accepted")
        require(pop(pair, link) == bytes([94, 80, 12]), "Timing accuracy")
        retries = classic("accuracy_retries")
        require(pair.factory.read(retries, "B") == (2,), "Timing wait starts at two")
        for count, opcode in enumerate(waits, 1):
            require(advance(pair, opcode) == (0, 19), "Waiting for timing")
            require(pair.factory.read(retries, "B") == (2-count,), "Remaining timing waits")
            require(pop(pair, link) is None, "Timing request sent once")
        state = advance(pair, reply)
        maximum = (1, 3, 5, 5)[features]
        require(state == (0, 23), "Negotiating slots")
        for kind in (90, 92):
            require(pop(pair, link) == bytes([kind, maximum]), "Slot negotiation")
        require(advance(pair, 6, 92) == (0, 26), "Request link key")
        require(event(pair) == b"\x17\6"+PEER, "Key request")
    for mask in range(32):
        unrelated = 0xff if mask & 16 else 0
        for cpu in pair.both:
            cpu.write(at("hci_info", "features[0][6]"), "B", (unrelated & ~8) | ((mask & 1) * 8))
            cpu.write(at("hci_info", "features[1]"), "B", (unrelated & ~1) | ((mask >> 1) & 1))
            cpu.write(classic("features[6]"), "B", (unrelated & ~8) | ((mask & 4) * 2))
            cpu.write(classic("extended_features[0]"), "B", (unrelated & ~1) | ((mask >> 3) & 1))
        enabled = pair.call("lmp_supports_ssp", FIRST, result=True)
        require(enabled == (mask & 15 == 15), "Controller and host SSP capabilities")
    return pair.results()


def test_switch(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(classic("stage"), "4B", 10, 0, 0, 1)
        cpu.write(classic("encryption"), "B", 4)
    require(advance(pair) == (9, 54), "Pause before switch")
    require(pop(pair, link) == bytes([254, 23]), "Pause request")
    require(advance(pair, 254, 23) == (9, 50), "Stop encryption")
    require(pop(pair, link) == bytes([36]), "Stop request")
    require(advance(pair, 6, 36) == (9, 60), "Switch after stop")
    require(pop(pair, link)[0] == 38, "Switch request")
    for opcode, extended in ((6, 36), (8, 36), (36, 38)):
        require(advance(pair, opcode, extended) == (9, 60), "Only a switch response ends the wait")
    require(pop(pair, link) is None, "No reply to an unrelated response")
    require(advance(pair, 6, 38) == (9, 43), "Wait for acceptance")
    require(advance(pair, 8, 34) == (9, 43), "Start rejected")
    require(advance(pair, 6, 34) == (10, 0), "Encryption restored")
    require(event(pair) == bytes.fromhex("08 04 00 0800 01"), "Encryption change")
    for cpu in pair.both:
        cpu.write(classic("stage"), "4B", 10, 0, 0, 1)
        cpu.write(classic("encryption"), "B", 0)
    require(advance(pair) == (10, 59), "Unencrypted request")
    require(pop(pair, link)[0] == 38, "Switch without pause")
    require(advance(pair, 8, 38) == (10, 0), "Switch rejected")
    return pair.results()


def test_switch_status(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)

    def setup(stage, step, switch=False):
        for cpu in pair.both:
            cpu.write(classic("stage"), "4B", stage, step, 0, switch)

    setup(0, 22)
    for cpu in pair.both:
        cpu.write(link + field("RadioLink.max_slots"), "B", 3)
    require(advance(pair) == (0, 23) and pop(pair, link) == b"\x5c\x03",
            "Request the current slot limit without another announcement")
    setup(10, 59)
    require(advance(pair, 6, 38) == (10, 59), "Keep waiting for the slot offset")
    require(advance(pair, 104) == (10, 60), "Slot offset received")
    setup(10, 0)
    require(advance(pair, 22) == (10, 0), "Discard the previous cipher context")
    setup(9, 48)
    require(advance(pair) == (9, 48), "An incoming stop wait needs no host action")
    setup(10, 49)
    require(advance(pair) == (10, 50) and pop(pair, link) == b"\x24", "Stop outside a switch")
    require(advance(pair, 6, 36) == (10, 50), "Stop acknowledged")
    require(advance(pair, 6, 34) == (10, 0), "Unrelated response returns to idle")

    setup(0, 25, True)
    require(advance(pair) == (0, 61) and pop(pair, link)[0] == 38, "Switch during setup")
    require(advance(pair, 6, 38) == (0, 61), "Wait for completion after acceptance")
    require(advance(pair, 8, 36) == (0, 61), "Only a switch rejection ends the wait")
    for cpu in pair.both:
        cpu.write(classic("encryption_flags"), "B", 1)
    require(advance(pair, 8, 38) == (0, 26), "Rejected switch with pending authentication")
    require(event(pair) == b"\x17\x06" + PEER, "Request key for the original role")

    # The encryption event precedes a pending role notification, even
    # if the earlier attempt to switch roles failed.
    for result, status in ((2, 0), (3, 53)):
        pair.call("lmp_role_open", FIRST)
        change = pair.read_pointer(classic("role_switch"))
        for cpu in pair.both:
            cpu.write(change + field("RoleSwitch.changed"), "B", 1)
            cpu.write(change + field("RoleSwitch.state"), "B", result)
        setup(9, 60)
        require(advance(pair, 8, 38) == (9, 42), "Restart after switch rejection")
        setup(9, 43)
        require(advance(pair, 6, 34) == (10, 0), "Restart accepted")
        require(event(pair) == bytes.fromhex("08 04 00 0800 01"), "Encryption notification")
        require(event(pair) == bytes((18, 8, status)) + PEER + b"\0", "Deferred role notification")
        require(pair.factory.read(classic("role_switch"), "I") == (0,), "Release the switch timer")

    # A failure reported by the radio while the switch is still active
    # tears down the connection instead of waiting for a restart.
    setup(9, 61)
    pair.call("lmp_role_open", FIRST)
    change = pair.read_pointer(classic("role_switch"))
    for cpu in pair.both:
        cpu.write(change + field("RoleSwitch.state"), "B", 3)
    notify(pair, link, 4)
    require(event(pair) == bytes((18, 8, 53)) + PEER + b"\0", "Failed switch")
    require(event(pair) == IDLE and not event(pair), "Link no longer active")
    require(pair.factory.read(classic("handle"), "H") == (0,), "Release handle")
    return pair.results()


def test_stop_reply(elf, app):
    pair, _ = connected(elf, app, DiscoveryPort)

    class StopRejected(Exception):
        pass

    def stop(*_):
        raise StopRejected

    packet = DATA+40

    # A negative reply to a local stop reaches the assertion handler
    # both during a role change and on an established connection.
    for stage in (9, 10):
        for cpu in pair.both:
            cpu.write(classic("stage"), "BBB", stage, 50, 0)
            cpu.write(DATA, "I", 0)
            cpu.write(packet + field("ReceivePacket.length"), "H", 3)
            cpu.store(packet + field("ReceivePacket.data"), bytes((8, 18, 12)))
            cpu.hook(cpu.symbols["cpu_assert_debug"], stop)
            try:
                cpu.call(cpu.symbols["lmp_master"], FIRST, packet, DATA, budget=50000)
            except StopRejected:
                if cpu is pair.factory:
                    # The return address within the factory's own code.
                    require(cpu.cpu.get_reg("rets") == cpu.at("lmp_master") + 440,
                            "Stop reply assertion site")
                continue
            raise AssertionError("Rejected stop did not reach the assertion handler")
        pair.check("Rejected stop")
        require(pair.factory.read(classic("phase"), "BB") == (stage, 50), "Keep pending stop")
    return pair.results()


def test_mode(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    start = b"\x22"+bytes.fromhex("78563412")*4
    for opcode, extended, accepted in (
            (32, 0, True), (6, 32, True), (8, 32, False), (6, 34, False), (0, 0, False)):
        for cpu in pair.both:
            cpu.regs[RANDOM] = 0x12345678
            cpu.write(classic("stage"), "BBB", 7, 41, 0)
            cpu.write(classic("key_size"), "B", 16)
        result = pair.call("lmp_master_encrypt", FIRST, opcode, extended, DATA,
                           result=True, budget=150000)
        require(result == 0, "No role handoff while waiting for the key size")
        step, = pair.factory.read(classic("step"), "B")
        require(step == (43 if accepted else 41), "Direct and acknowledged key size")
        require(pop(pair, link) == (start if accepted else None), "Conditional start packet")

    for cpu in pair.both:
        cpu.write(classic("stage"), "BBB", 9, 60, 0)
    require(advance(pair, 8, 38) == (9, 42), "Restart requested on rejected switch")
    require(advance(pair) == (9, 42), "Remain in the restart step after sending")
    require(pop(pair, link) == start, "Restart packet uses the negotiated key size")

    for role, state, status in ((0, 2, 0), (1, 2, 0), (1, 1, 53)):
        pair.call("lmp_role_open", FIRST)
        change = pair.read_pointer(classic("role_switch"))
        require(change, "Pending role change")
        for cpu in pair.both:
            cpu.write(classic("stage"), "BBB", 7, 43, role)
            cpu.write(classic("role_handler"), "I", cpu.symbols["lmp_master"])
            cpu.write(change + field("RoleSwitch.state"), "B", state)
            cpu.write(change + field("RoleSwitch.changed"), "B", 1)
        pair.call("lmp_master_encrypt", FIRST, 6, 34, DATA, budget=15000)
        require(event(pair) == bytes.fromhex("08 04 00 0800 01"), "Encryption before role change")
        require(event(pair) == bytes([18, 8, status])+PEER+bytes([role]), "Role change result")
        require(pair.factory.read(classic("role_switch"), "I") == (0,), "Consumed role change")
        handler = at("lmp_slave") if role else at("lmp_master")
        require(pair.factory.read(classic("role_handler"), "I") == (handler,),
                "Restored role handler")

    # An acknowledged request on a responder link transfers the negotiation
    # to the slave handler without sending a key-size request of its own.
    for cpu in pair.both:
        cpu.write(classic("stage"), "BBB", 7, 39, 1)
        cpu.write(classic("role_handler"), "I", cpu.symbols["lmp_master"])
    result = pair.call("lmp_master_encrypt", FIRST, 6, 30, DATA, result=True)
    require(result == 2 and pair.factory.read(classic("phase"), "BB") == (8, 46),
            "Wait for peer key size")
    require(pair.factory.read(classic("role_handler"), "I") == (at("lmp_slave"),),
            "Hand off to slave")
    require(pop(pair, link) is None, "No duplicate request")
    return pair.results()
