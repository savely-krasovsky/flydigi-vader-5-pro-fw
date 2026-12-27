"""Role switch timing, packet order, timer callbacks and controller messages."""

from itertools import product

from diff_classic_clock import CLOCK, SLOTS, fire
from diff_discovery import DATA, DESCRIPTOR, INFO, PEER, event
from diff_exchange import FRAMES
from diff_sniff import FIRST, LINKS, pop, setup
from machine import require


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

        cpu.hook(cpu.symbols.get("lmp_decode", 0x1E1D04E), decode)
        cpu.write(DATA, "I", command)
    name, address = ("lmp_slave", 0x1E1E152) if slave else ("lmp_master", 0x1E1EAE0)
    result = pair.call(name, address, FIRST, DATA+40 if opcode else 0, DATA,
                       result=True, budget=50000)
    require(result == 0, f"{name} waits for next input")
    return pair.factory.read(FIRST+40, "BB")


def compare(elf, app):
    pair = setup(elf, app)
    for shift, fraction, role in product((0, 1, 0x7ffffff),
                                          (0, 1, 624, 625, 626, 1249, 1250, 1251, 0xffff),
                                          (0, 8)):
        for cpu in pair.both:
            cpu.write(FRAMES+48, "I", shift)
            cpu.write(FRAMES+56, "H", fraction)
            cpu.write(FRAMES+16, "H", 0)
            cpu.write(LINKS+39, "B", role)
        offset = pair.call("radio_slot_offset", 0x1E225D8, LINKS, result=True)
        phase = fraction - 16 if role else fraction
        phase = (phase + 0x8000) % 0x10000 - 0x8000
        duration = 625 if shift & 1 else 1250
        if phase > 625:
            duration = 1875 - duration
            phase %= 625
        require(offset == duration - phase, "Signed phase and odd/even slot transition")

    for role, status in product((0, 1), (0, 53)):
        pair.call("lmp_role_changed", 0x1E1CEBA, role, LINKS, status)
        require(event(pair) == bytes((18, 8, status)) + PEER + bytes([role]), "Role change event")
    for status in (0, 4, 0x141, 0xefee):
        for cpu in pair.both:
            cpu.write(FIRST+78, "H", status | 0x1000)
        pair.call("lmp_resume_encryption", 0x1E1E0EC, FIRST)
        pair.call("lmp_resume_encryption", 0x1E1E0EC, FIRST)
        require(pop(pair) == b"\xfe\x18" and pop(pair) is None, "Single resume")
        require(pair.factory.read(FIRST+78, "H") == (status,), "Preserved link status")
    for cpu in pair.both:
        cpu.write(FIRST+78, "H", 0)
    # At 0x7ffff05, rounding the final odd slot reaches 0x8000000.
    # The request keeps that value. The timeout always uses native slots.
    change = None
    for now in (0, 1, 2, 0x7ffff04, 0x7ffff05, 0x7ffff06, 0x7ffff07, 0x7ffffff):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(FIRST+42, "B", 0)
        pair.call("lmp_role_switch", 0x1E1DCAC, FIRST)
        instant = (now + 250) & 0x7ffffff
        instant += instant & 1
        require(pop(pair) == b"\x26" + instant.to_bytes(4, "little"), "Even switch instant")
        if change is None:
            change, = pair.factory.read(FIRST+132, "I")
            pair.windows += ((change, 20),)
        require(pair.factory.read(FIRST+132, "I") == (change,), "Reuse pending switch")
        require(pair.factory.read(change+4, "I") == (instant,), "Instant retained for scheduling")
        require(pair.factory.read(change+11, "BBB") == (1, 0, 255), "One active timer")
        require(pair.factory.regs[SLOTS+4] == now+256, "Switch timeout")
    for cpu in pair.both:
        cpu.write(FIRST+42, "B", 1)
        cpu.write(FRAMES+48, "I", 2)
        cpu.write(FRAMES+56, "H", 11)
        cpu.write(LINKS+39, "B", 0)
        cpu.regs[CLOCK] = 100
    pair.call("lmp_role_switch", 0x1E1DCAC, FIRST)
    local = pair.factory.load(INFO+115, 6)
    require(pop(pair) == b"\x69" + (1250-11).to_bytes(2, "little") + local, "Slot offset")
    require(pop(pair) == b"\x27" + (352).to_bytes(4, "little"), "Switch on piconet clock")
    require(pair.factory.read(FIRST+41, "B") == (60,), "Wait for switch acceptance")
    require(pair.factory.read(change+4, "I") == (352,), "Peer clock shared with scheduler")
    require(pair.factory.regs[SLOTS+4] == 0x7ffffff+256, "Slave request leaves timeout intact")
    pair.call("lmp_role_close", 0x1E1E10C, FIRST)
    return pair.results()


def compare_timeout(elf, app):
    pair = setup(elf, app)
    pair.call("lmp_role_request", 0x1E1DC38, FIRST)
    change, = pair.factory.read(FIRST+132, "I")
    pair.windows += ((change, 20),)
    pending, done, other = 1 << 5, 1 << 13, 1 << 8
    for cpu in pair.both:
        cpu.write(FIRST+80, "I", pending | other)
    fire(pair, 256, 1)
    require(pair.factory.read(change+11, "B") == (3,), "Timed out")
    require(pair.factory.read(change+15, "B") == (1,), "Failure ready for the controller")
    require(pair.factory.read(FIRST+80, "I") == (other,), "Drop only the pending bit on timeout")
    require(pair.factory.read(FIRST+43, "B") == (1,), "Allow another switch")
    pair.call("task_wait", 0x2646, DESCRIPTOR, result=True)
    require(pair.factory.read(DESCRIPTOR, "4I") == (0x400001, LINKS, 4, 1), "Role event in mailbox")
    for target in (1, 0):
        for cpu in pair.both:
            cpu.write(FIRST+80, "I", pending | other)
            cpu.write(change+15, "B", 0)
        pair.call("lmp_role_result", 0x1E1E8EE, LINKS, 0)
        require(pair.factory.read(FIRST+42, "B") == (target,), "New role")
        require(pair.factory.read(FIRST, "B") == (target,), "New transaction")
        require(pair.factory.read(change+11, "B") == (2,), "Complete")
        require(pair.factory.read(change+15, "B") == (1,), "Publish completion")
        require(pair.factory.read(FIRST+80, "I") == (done | other,), "Replace pending with done")
    return pair.results()
