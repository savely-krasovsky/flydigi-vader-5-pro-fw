"""Outgoing BR/EDR negotiation, authentication requests and encrypted role changes."""

from diff_discovery import DATA, DEVICE, INFO, PEER, RANDOM, event, intervals, setup
from diff_lmp_event import notify
from diff_lmp_release import connected
from diff_radio_link import open_link
from diff_sniff import FIRST, pop
from machine import require


def advance(pair, opcode=0, extended=0, reason=0, command=0):
    # Isolate role handling from the shared packet decoder. A host-only
    # transition does not call the decoder at all.
    for cpu in pair.both:
        def decode(link, packet, op, ext, m=cpu):
            require((link, packet) == (FIRST, DATA+40), "Decoder arguments")
            dst, = m.read(m.cpu.get_reg("sp"), "I")
            m.write(op, "B", opcode)
            m.write(ext, "B", extended)
            m.write(dst, "B", reason)

        cpu.hook(cpu.symbols.get("lmp_decode", 0x1E1D04E), decode)
        cpu.write(DATA, "I", command)
    result = pair.call("lmp_master", 0x1E1EAE0, FIRST, DATA+40 if opcode else 0, DATA,
                       result=True, budget=50000)
    require(result == 0, "Master waits for next input")
    return pair.factory.read(FIRST+40, "BB")


def compare(elf, app):
    pair = setup(elf, app)
    link = open_link(pair, 0, 0)
    notify(pair, link, 1)
    require(pair.factory.read(FIRST+140, "I") == (0x1E1EAE0,), "Outgoing link handler")
    require(intervals(pair) == [5000], "Link timeout")
    require(pop(pair, link) == b"\x4e" + pair.factory.load(INFO+121, 8), "First feature request")
    for features in range(4):
        for cpu in pair.both:
            cpu.write(FIRST+40, "BB", 0, 2)
            cpu.write(FIRST+78, "HI", 0, 1)
            cpu.write(FIRST+90, "B", features)
            cpu.write(FIRST+97, "B", (features & 1) << 7)
            cpu.write(DEVICE+4, "BB", 80, 12)
        require(advance(pair, 76, command=0x411) == (0, 2), "Early authentication")
        require(advance(pair, 80) == (0, 4), "Version requested")
        require(pop(pair, link)[0] == 74, "Version request")
        state = advance(pair, 76)
        if features & 1:
            require(state == (0, 6), "Extended features requested")
            require(pop(pair, link) == bytes([254, 3, 1, 1])+pair.factory.load(INFO+129, 8),
                    "Feature page one")
            state = advance(pair, 254, 4)
        require(state == (0, 11) and pop(pair, link) == b"\x66", "Host connection request")
        require(advance(pair, 8, 102) == (0, 11), "Connection rejected")
        require(advance(pair, 6, 102) == (0, 15), "Connection accepted")
        require(pop(pair, link) == bytes([254, 11, 1]), "Packet table request")
        require(advance(pair, 254, 1, 11) == (0, 19), "Table accepted")
        require(pop(pair, link) == bytes([94, 80, 12]), "Timing accuracy")
        if features & 2:
            for count in (1, 0):
                require(advance(pair) == (0, 19), "Waiting for timing")
                require(pair.factory.read(FIRST+84, "B") == (count,), "Remaining attempts")
            state = advance(pair)
        else:
            state = advance(pair, 96)
        maximum = (1, 3, 5, 5)[features]
        require(state == (0, 23), "Negotiating slots")
        for kind in (90, 92):
            require(pop(pair, link) == bytes([kind, maximum]), "Slot negotiation")
        require(advance(pair, 6, 92) == (0, 26), "Request link key")
        require(event(pair) == b"\x17\6"+PEER, "Key request")
    for mask in range(32):
        unrelated = 0xff if mask & 16 else 0
        for cpu in pair.both:
            cpu.write(INFO+127, "B", (unrelated & ~8) | ((mask & 1) * 8))
            cpu.write(INFO+129, "B", (unrelated & ~1) | ((mask >> 1) & 1))
            cpu.write(FIRST+96, "B", (unrelated & ~8) | ((mask & 4) * 2))
            cpu.write(FIRST+98, "B", (unrelated & ~1) | ((mask >> 3) & 1))
        enabled = pair.call("lmp_supports_ssp", 0x1E278F4, FIRST, result=True)
        require(enabled == (mask & 15 == 15), "Controller and host SSP capabilities")
    return pair.results()


def compare_switch(elf, app):
    pair, link = connected(elf, app)
    for cpu in pair.both:
        cpu.write(FIRST+40, "4B", 10, 0, 0, 1)
        cpu.write(FIRST+78, "B", 4)
    require(advance(pair) == (9, 54), "Pause before switch")
    require(pop(pair, link) == bytes([254, 23]), "Pause request")
    require(advance(pair, 254, 23) == (9, 50), "Stop encryption")
    require(pop(pair, link) == bytes([36]), "Stop request")
    require(advance(pair, 6, 36) == (9, 60), "Switch after stop")
    require(pop(pair, link)[0] == 38, "Switch request")
    require(advance(pair, 6, 38) == (9, 43), "Wait for acceptance")
    require(advance(pair, 8, 34) == (9, 43), "Start rejected")
    require(advance(pair, 6, 34) == (10, 0), "Encryption restored")
    require(event(pair) == bytes.fromhex("08 04 00 0800 01"), "Encryption change")
    for cpu in pair.both:
        cpu.write(FIRST+40, "4B", 10, 0, 0, 1)
        cpu.write(FIRST+78, "B", 0)
    require(advance(pair) == (10, 59), "Unencrypted request")
    require(pop(pair, link)[0] == 38, "Switch without pause")
    require(advance(pair, 8, 38) == (10, 0), "Switch rejected")
    return pair.results()


def compare_mode(elf, app):
    pair, link = connected(elf, app)
    for opcode, extended, accepted in (
            (32, 0, True), (6, 32, True), (8, 32, False), (6, 34, False), (0, 0, False)):
        for cpu in pair.both:
            cpu.regs[RANDOM] = 0x12345678
            cpu.write(FIRST+40, "BBB", 7, 41, 0)
            cpu.write(FIRST+74, "B", 16)
        result = pair.call("lmp_master_encrypt", 0x1E281E8, FIRST, opcode, extended, DATA,
                           result=True, budget=150000)
        require(result == 0, "No role handoff while waiting for the key size")
        step, = pair.factory.read(FIRST+41, "B")
        require(step == (43 if accepted else 41), "Direct and acknowledged key size")
        start = b"\x22"+bytes.fromhex("78563412")*4
        require(pop(pair, link) == (start if accepted else None), "Conditional start packet")

    for role, state, status in ((0, 2, 0), (1, 2, 0), (1, 1, 53)):
        pair.call("lmp_role_open", 0x1E1CF7E, FIRST)
        change, = pair.factory.read(FIRST+132, "I")
        require(change, "Pending role change")
        for cpu in pair.both:
            cpu.write(FIRST+40, "BBB", 7, 43, role)
            cpu.write(FIRST+140, "I", 0x1E1EAE0)
            cpu.write(change+11, "B", state)
            cpu.write(change+15, "B", 1)
        pair.call("lmp_master_encrypt", 0x1E281E8, FIRST, 6, 34, DATA, budget=15000)
        require(event(pair) == bytes.fromhex("08 04 00 0800 01"), "Encryption before role change")
        require(event(pair) == bytes([18, 8, status])+PEER+bytes([role]), "Role change result")
        require(pair.factory.read(FIRST+132, "I") == (0,), "Consumed role change")
        handler = 0x1E1E152 if role else 0x1E1EAE0
        require(pair.factory.read(FIRST+140, "I") == (handler,), "Restored role handler")
    return pair.results()
