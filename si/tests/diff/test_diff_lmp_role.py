"""Role switch timing, packet order, timer callbacks and controller messages."""

from itertools import product

from addresses import at, field, size
from machine import require
from test_diff_classic_clock import CLOCK, SLOTS, fire
from test_diff_discovery import DATA, DESCRIPTOR, PEER, event
from test_diff_exchange import radio_frame
from test_diff_sniff import FIRST, LINKS, classic, pop, radio_link, setup


def advance(pair, opcode=0, extended=0, reason=0, command=0, *, slave=False):
    # Isolate role handling from the shared packet decoder. A host-only
    # transition does not call the decoder at all.
    for cpu in pair.both:
        def decode(link, packet, op, ext, m=cpu):
            require((link, packet) == (FIRST, DATA+40), "Decoder arguments")
            dst, = m.read(m.cpu.get_reg("sp"), "I")
            m.write(op, "B", opcode)
            m.write(ext, "B", extended)
            m.write(dst, "B", reason)

        cpu.hook(cpu.symbols["lmp_decode"], decode)
        cpu.write(DATA, "I", command)
    name = "lmp_slave" if slave else "lmp_master"
    result = pair.call(name, FIRST, DATA+40 if opcode else 0, DATA,
                       result=True, budget=50000)
    require(result == 0, f"{name} waits for next input")
    return pair.factory.read(classic("phase"), "BB")


def test_lmp_role(elf, app):
    pair = setup(elf, app)
    for shift, fraction, role in product((0, 1, 0x7ffffff),
                                          (0, 1, 624, 625, 626, 1249, 1250, 1251, 0xffff),
                                          (0, 8)):
        for cpu in pair.both:
            cpu.write(radio_frame("clock_offset_low"), "I", shift)
            cpu.write(radio_frame("bit_offset"), "H", fraction)
            cpu.write(radio_frame("window"), "H", 0)
            cpu.write(radio_link("link_flags"), "B", role)
        offset = pair.call("radio_slot_offset", LINKS, result=True)
        phase = fraction - 16 if role else fraction
        phase = (phase + 0x8000) % 0x10000 - 0x8000
        duration = 625 if shift & 1 else 1250
        if phase > 625:
            duration = 1875 - duration
            phase %= 625
        require(offset == duration - phase, "Signed phase and odd/even slot transition")

    for role, status in product((0, 1), (0, 53)):
        pair.call("lmp_role_changed", role, LINKS, status)
        require(event(pair) == bytes((18, 8, status)) + PEER + bytes([role]), "Role change event")
    for status in (0, 4, 0x141, 0xefee):
        for cpu in pair.both:
            cpu.write(classic("encryption_status"), "H", status | 0x1000)
        pair.call("lmp_resume_encryption", FIRST)
        pair.call("lmp_resume_encryption", FIRST)
        require(pop(pair) == b"\xfe\x18" and pop(pair) is None, "Single resume")
        require(pair.factory.read(classic("encryption_status"), "H") == (status,),
                "Preserved link status")
    for cpu in pair.both:
        cpu.write(classic("encryption_status"), "H", 0)
    # At 0x7ffff05, rounding the final odd slot reaches 0x8000000.
    # The request keeps that value. The timeout always uses native slots.
    change = None
    for now in (0, 1, 2, 0x7ffff04, 0x7ffff05, 0x7ffff06, 0x7ffff07, 0x7ffffff):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(classic("role"), "B", 0)
        pair.call("lmp_role_switch", FIRST)
        instant = (now + 250) & 0x7ffffff
        instant += instant & 1
        require(pop(pair) == b"\x26" + instant.to_bytes(4, "little"), "Even switch instant")
        if change is None:
            change, = pair.factory.read(classic("role_switch"), "I")
            pair.windows += ((change, size("RoleSwitch")),)
        require(pair.factory.read(classic("role_switch"), "I") == (change,), "Reuse pending switch")
        require(pair.factory.read(change + field("RoleSwitch.instant"), "I") == (instant,),
                "Instant retained for scheduling")
        require(pair.factory.read(change + field("RoleSwitch.state"), "BBB") == (1, 0, 255),
                "One active timer")
        require(pair.factory.regs[SLOTS+4] == now+256, "Switch timeout")
    for cpu in pair.both:
        cpu.write(classic("role"), "B", 1)
        cpu.write(radio_frame("clock_offset_low"), "I", 2)
        cpu.write(radio_frame("bit_offset"), "H", 11)
        cpu.write(radio_link("link_flags"), "B", 0)
        cpu.regs[CLOCK] = 100
    pair.call("lmp_role_switch", FIRST)
    local = pair.factory.load(at("hci_info", "address"), 6)
    require(pop(pair) == b"\x69" + (1250-11).to_bytes(2, "little") + local, "Slot offset")
    require(pop(pair) == b"\x27" + (352).to_bytes(4, "little"), "Switch on piconet clock")
    require(pair.factory.read(classic("step"), "B") == (60,), "Wait for switch acceptance")
    require(pair.factory.read(change + field("RoleSwitch.instant"), "I") == (352,),
            "Peer clock shared with scheduler")
    require(pair.factory.regs[SLOTS+4] == 0x7ffffff+256, "Slave request leaves timeout intact")
    pair.call("lmp_role_close", FIRST)
    return pair.results()


def test_timeout(elf, app):
    pair = setup(elf, app)
    pair.call("lmp_role_request", FIRST)
    change, = pair.factory.read(classic("role_switch"), "I")
    pair.windows += ((change, size("RoleSwitch")),)
    pending, done, other = 1 << 5, 1 << 13, 1 << 8
    for cpu in pair.both:
        cpu.write(classic("state"), "I", pending | other)
    fire(pair, 256, 1)
    require(pair.factory.read(change + field("RoleSwitch.state"), "B") == (3,), "Timed out")
    require(pair.factory.read(change + field("RoleSwitch.changed"), "B") == (1,),
            "Failure ready for the controller")
    require(pair.factory.read(classic("state"), "I") == (other,),
            "Drop only the pending bit on timeout")
    require(pair.factory.read(classic("switch_role"), "B") == (1,), "Allow another switch")
    pair.call("task_wait", DESCRIPTOR, result=True)
    require(pair.factory.read(DESCRIPTOR, "4I") == (0x400001, LINKS, 4, 1), "Role event in mailbox")
    for target in (1, 0):
        for cpu in pair.both:
            cpu.write(classic("state"), "I", pending | other)
            cpu.write(change + field("RoleSwitch.changed"), "B", 0)
        pair.call("lmp_role_result", LINKS, 0)
        require(pair.factory.read(classic("role"), "B") == (target,), "New role")
        require(pair.factory.read(FIRST, "B") == (target,), "New transaction")
        require(pair.factory.read(change + field("RoleSwitch.state"), "B") == (2,), "Complete")
        require(pair.factory.read(change + field("RoleSwitch.changed"), "B") == (1,),
                "Publish completion")
        require(pair.factory.read(classic("state"), "I") == (done | other,),
                "Replace pending with done")
    return pair.results()
