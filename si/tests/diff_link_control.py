"""Classic link control from HCI packets and internal controller requests."""

from struct import pack

from diff_classic_clock import CLOCK
from diff_discovery import DATA, PEER, REQUEST, command, event, intervals, setup as discovery_setup
from diff_exchange import FRAMES
from diff_inquiry import INQUIRY
from diff_sniff import FIRST, LINKS, SECOND, pop, setup
from machine import require

ROLE = 0x1DF6500


def status(opcode, code=0):
    return pack("<BBBBH", 15, 4, code, 1, opcode)


def complete(opcode, payload=b""):
    return pack("<BBBH", 14, 4+len(payload), 1, opcode) + b"\0" + payload


def compare(elf, app):
    pair = setup(elf, app)
    features = bytes(range(16))
    for cpu in pair.both:
        cpu.store(FIRST+90, features)
        cpu.write(FRAMES+48, "I", 0x123456)
    for opcode in (0x041b, 0x041c, 0x041f):
        command(pair, opcode, b"\x06\0\x02")
        require(event(pair) == status(opcode, 0 if opcode == 0x041f else 2), "Missing handle")
        require(event(pair) is None, "No remote response")
        for slave in (False, True):
            for cpu in pair.both:
                cpu.write(LINKS+39, "B", 8*slave)
            command(pair, opcode, b"\x08\xd0\x02")
            require(event(pair) == status(opcode), "Link control accepted")
            if opcode == 0x041b:
                expected = bytes.fromhex("0b 0b 00 0800") + features[:8]
            elif opcode == 0x041c:
                expected = bytes.fromhex("23 0d 00 0800 01 01") + features[8:]
            elif slave:
                expected = bytes.fromhex("1c 05 00 0800 5634")
            else:
                expected = None
                require(pop(pair) == b"\x0a", "Request clock offset over LMP")
            require(event(pair) == expected, "Remote link information")

    command(pair, 0x041D, b"\x08\xd0")
    require(event(pair) == status(0x041D), "Remote version on a Classic handle")
    require(pop(pair) == bytes.fromhex("4a 0a d605 bb22"), "Version request over LMP")

    command(pair, 0x0419, PEER + b"\x01\0\0\0")
    require(event(pair) == status(0x0419) and pop(pair) == b"\x02\0", "Request name on link")
    for opcode in (0x400, 0x403, 0x406, 0x40a, 0x41d, 0x430, 0xc5f, 0xc61):
        handled = pair.call("classic_link_control", 0x1E20106, opcode, DATA, result=True)
        require(not handled, "Unhandled command")
    return pair.results()


def compare_requests(elf, app):
    pair = setup(elf, app)
    for cpu in pair.both:
        cpu.write(SECOND+140, "I", ROLE)

        def role(connection, packet, request, _, machine=cpu):
            machine.events.append((connection, packet, machine.load(request, len(expected))))
            return int(len(machine.events) == 1)

        cpu.hook(ROLE, role)
    address = PEER[::-1]
    data = bytes(range(4, 21))
    # Only the active member of the request union is defined by each opcode.
    options = {
        0x409: pack("<I", 4), 0x40b: data[:16], 0x40c: b"", 0x40d: pack("<I", 4) + data[1:],
        0x40e: b"", 0x411: b"", 0x413: pack("<I", 4), 0x42b: pack("<III", 4, 5, 6),
        0x42c: b"", 0x42d: b"", 0x42e: b"", 0x42f: b"", 0xc60: b"",
    }
    for opcode, fields in options.items():
        expected = pack("<I", opcode) + fields
        param = b"\x09\xf0" if opcode in (0x411, 0x413) else address
        for cpu in pair.both:
            cpu.store(DATA, param + data)
        require(pair.call("classic_link_control", 0x1E20106, opcode, DATA, result=True),
                "Link manager command")
        for cpu in pair.both:
            require(cpu.events == [(SECOND, 0, expected)]*2, f"Role request {opcode:#x}")
        reply = status(opcode) if opcode in (0x409, 0x411, 0x413) else complete(opcode, address)
        require(event(pair) == reply, "Command notification")
    pair.call("lmp_process", 0x1E1F182, FIRST, 0, 0)
    return pair.results()


def compare_commands(elf, app):
    pair = discovery_setup(elf, app)

    def internal(opcode, fields=b""):
        for cpu in pair.both:
            cpu.write(DATA, "I", opcode)
            cpu.store(DATA+4, fields)
        pair.call("lmp_command", 0x1E1FE4A, DATA, budget=50000)

    for queued in (True, False):
        if queued:
            command(pair, 0x0401, bytes.fromhex("338b9e 02 03"))
            require(event(pair) == status(0x0401), "Start inquiry")
        else:
            internal(0x0401, pack("<III", 0x9e8b33, 2, 3))
        require(pair.factory.read(INQUIRY, "I")[0], "Inquiry active")
        for cpu in pair.both:
            cpu.reads[CLOCK] = list(range(1000, 1010))
        if queued:
            command(pair, 0x0402)
            require(event(pair) == complete(0x0402), "Cancel inquiry")
        else:
            internal(0x0402)
        require(event(pair) == b"\1\1\0", "Inquiry finished")
        for cpu in pair.both:
            cpu.reads.clear()
        for opcode in (0x405, 0x419):
            if queued:
                command(pair, opcode, PEER + (b"\0\0" if opcode == 0x405 else b"") + b"\2\0\0\0\0")
                require(event(pair) == status(opcode), "Page command")
            else:
                internal(opcode, PEER + b"\0\0" + (pack("<III", 0, 0x9234, 2) if opcode == 0x405
                                                     else pack("<I", 2)))
            require(intervals(pair) == [20], "Page pending")
            require(pair.factory.load(REQUEST, 8) == PEER + bytes((opcode == 0x419, 2)), "Page type")
            internal(0xcfd)
            require(bool(event(pair)) == (opcode == 0x405), "Page cancellation")
    internal(0xc1a, pack("<I", 3))
    require(intervals(pair) == [10, 300], "Scan command")
    internal(0xc1a, pack("<I", 0))
    internal(0xcfe, PEER)
    internal(0x456)
    return pair.results()
