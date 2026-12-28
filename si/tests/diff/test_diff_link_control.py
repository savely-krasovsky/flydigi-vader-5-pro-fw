"""Classic link control from HCI packets and internal controller requests."""

from struct import pack

from addresses import at
from kernel import LOCK_DEPTH
from machine import require
from test_diff_classic_clock import CLOCK
from test_diff_discovery import DATA, PEER, REQUEST, command, event, intervals
from test_diff_discovery import setup as discovery_setup
from test_diff_exchange import radio_frame
from test_diff_inquiry import INQUIRY
from test_diff_sniff import FIRST, LINKS, SECOND, classic, pop, radio_link, setup

ROLE = 0x1DF6500
# Where the queue code returns to after its wait for a message.
MESSAGE_RETURN = at("queue_receive") + 464


def status(opcode, code=0):
    return pack("<BBBBH", 15, 4, code, 1, opcode)


def complete(opcode, payload=b""):
    return pack("<BBBH", 14, 4+len(payload), 1, opcode) + b"\0" + payload


def test_link_control(elf, app):
    pair = setup(elf, app)
    features = bytes(range(16))
    for cpu in pair.both:
        cpu.store(classic("features"), features)
        cpu.write(radio_frame("clock_offset_low"), "I", 0x123456)
    for opcode in (0x041b, 0x041c, 0x041f):
        command(pair, opcode, b"\x06\0\x02")
        require(event(pair) == status(opcode, 0 if opcode == 0x041f else 2), "Missing handle")
        require(event(pair) is None, "No remote response")
        for slave in (False, True):
            for cpu in pair.both:
                cpu.write(radio_link("link_flags"), "B", 8*slave)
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
        handled = pair.call("classic_link_control", opcode, DATA, result=True)
        require(not handled, "Unhandled command")
    feature_handoff(pair)
    # Detach by address after the handle change. Repeating the command
    # cannot enqueue a second detach for the same peer.
    for cpu in pair.both:
        cpu.write(DATA, "I6s", 0xcfe, PEER)
        cpu.hook(cpu.symbols["task_delay"],
                 lambda ticks, *_, m=cpu: m.events.append(ticks))
    for expected in (b"\x0e\x13", None):
        pair.call("lmp_command", DATA)
        for cpu in pair.both:
            require(cpu.events == ([20] if expected else []), "Delay only for a new detach")
            require(cpu.read(classic("error"), "B") == (0x13,), "Remote user termination reason")
        require(pop(pair) == expected and not pop(pair, LINKS+320), "Detach by address")
    counts, visited = pair.results()
    for opcode in (0x041b, 0x041c):
        failed, trace = feature_disconnect(elf, app, opcode)
        counts.update(failed)
        visited.update(trace)
    return counts, visited


def feature_handoff(pair):
    # The host can reassign a handle while observing Command Status.
    # Let the normal event formatter read the replacement link's page.
    features = bytes(reversed(range(16)))
    for cpu in pair.both:
        cpu.store(classic("features", 1), features)

        def send(kind, data, size, _, cpu=cpu):
            packet = cpu.load(data, size)
            cpu.events.append((kind, packet))
            if packet[0] == 15:
                cpu.write(classic("handle"), "H", 9)
                cpu.write(classic("handle", 1), "H", 8)

        cpu.hook(cpu.symbols["transport_send"], send)
    for opcode, response in ((0x041b, bytes.fromhex("0b 0b 00 0800") + features[:8]),
                             (0x041c, bytes.fromhex("23 0d 00 0800 01 01") + features[8:])):
        for cpu in pair.both:
            cpu.write(classic("handle"), "H", 8)
            cpu.write(classic("handle", 1), "H", 9)
            cpu.store(DATA, b"\x08\xd0\x02")
        pair.call("classic_link_control", opcode, DATA, result=True)
        for cpu in pair.both:
            require(cpu.events == [(4, status(opcode)), (4, response)], "Feature page owner")


def feature_disconnect(elf, app, opcode):
    # Losing the handle entirely during Command Status leads to the
    # BR23 assertion instead of a second event. Use fresh CPUs for each
    # request so the interrupt lock and terminal branch run untouched.
    pair = setup(elf, app)
    for cpu in pair.both:
        def disconnect(kind, data, size, _, cpu=cpu):
            packet = cpu.load(data, size)
            cpu.events.append((kind, packet))
            cpu.write(classic("handle"), "H", 7)

        def asserting(*_, cpu=cpu):
            cpu.terminated = True

        cpu.hook(cpu.symbols["transport_send"], disconnect)
        cpu.observe_call(cpu.symbols["cpu_assert_debug"], asserting)
        cpu.cpu.set_reg("icfg", 0x300)
    command(pair, opcode, b"\x08\xd0\x02")
    for cpu in pair.both:
        require(cpu.events == [(4, status(opcode))], "Unexpected response after disconnection")
        require(cpu.terminated and cpu.read(LOCK_DEPTH, "I") == (1,) and
                cpu.cpu.get_reg("icfg") == 0x100, "Feature query assertion lock")
    return pair.results()


def test_requests(elf, app):
    pair = setup(elf, app)
    for cpu in pair.both:
        cpu.write(classic("role_handler", 1), "I", ROLE)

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
        require(pair.call("classic_link_control", opcode, DATA, result=True),
                "Link manager command")
        for cpu in pair.both:
            require(cpu.events == [(SECOND, 0, expected)]*2, f"Role request {opcode:#x}")
        reply = status(opcode) if opcode in (0x409, 0x411, 0x413) else complete(opcode, address)
        require(event(pair) == reply, "Command notification")
    pair.call("lmp_process", FIRST, 0, 0)
    observe_request_lifetime(pair, address)
    return pair.results()


def observe_request_lifetime(pair, address):
    # Observe the envelope before the selected role reads it. The direct
    # and queued commands use different callers and different prior frames.
    words = [[], []]
    for cpu, samples in zip(pair.both, words, strict=True):
        def observe(connection, packet, request, _, cpu=cpu, samples=samples):
            require(connection == SECOND and not packet, "Host command route")
            samples.append((cpu.call_stack-request, *cpu.read(request, "II")))
            return 0

        cpu.hook(ROLE, observe)

    replies = ((0x42d, b""), (0x42e, bytes(4)), (0x42f, b""), (0xc60, bytes(1)))
    for opcode, payload in replies:
        command(pair, 0x409, address + b"\x01")
        require(event(pair) == status(0x409), "Queued connection status")
        command(pair, opcode, address + payload)
        expected = [(108, 0x409, 1)]
        if opcode == 0xc60:
            # The baseband command group does not route this opcode to
            # Classic link control, even though its local switch accepts it.
            require(event(pair) == bytes.fromhex("0e 04 01 60 0c 01"), "Unknown command")
        else:
            require(event(pair) == complete(opcode, address), "Queued reply")
            # The mailbox wait left a return PC at SP - 104.
            expected.append((108, opcode, MESSAGE_RETURN))
        for cpu, samples in zip(pair.both, words, strict=True):
            require(samples == [tuple(map(cpu.at, sample)) for sample in expected],
                    f"Queued request {opcode:#x}: {samples}")
            samples.clear()

    for opcode, payload in replies:
        # Direct calls leave the role from Accept Connection in this
        # slot. Do not drain the event queue between those calls.
        for code, data in ((0x409, b"\x01"), (opcode, payload)):
            for cpu in pair.both:
                cpu.store(DATA, address + data)
            pair.call("classic_link_control", code, DATA, result=True)
        for samples in words:
            require(samples == [(44, 0x409, 1), (44, opcode, 1)],
                    f"Direct request {opcode:#x}: {samples}")
            samples.clear()
        require(event(pair) == status(0x409), "Direct connection status")
        require(event(pair) == complete(opcode, address), "Direct reply")


def test_commands(elf, app):
    pair = discovery_setup(elf, app)

    def internal(opcode, fields=b""):
        for cpu in pair.both:
            cpu.write(DATA, "I", opcode)
            cpu.store(DATA+4, fields)
        pair.call("lmp_command", DATA, budget=50000)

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
            require(pair.factory.load(REQUEST, 8) == PEER + bytes((opcode == 0x419, 2)),
                    "Page type")
            internal(0xcfd)
            require(bool(event(pair)) == (opcode == 0x405), "Page cancellation")
    internal(0xc1a, pack("<I", 3))
    require(intervals(pair) == [10, 300], "Scan command")
    internal(0xc1a, pack("<I", 0))
    internal(0xcfe, PEER)
    internal(0x456)

    # Both cancellation paths emit 01 01 00. Check the encoder as
    # well as the bytes already observed through the host queue.
    for cpu in pair.both:
        def observe(event_code, fields, status_code, _, cpu=cpu):
            cpu.events.append((event_code, cpu.load(fields, 2), status_code))

        cpu.hook(cpu.symbols["hci_event"], observe)
    pair.call("classic_link_control", 0x0402, DATA, result=True)
    for cpu in pair.both:
        require(cpu.events == [(1, b"1\0", 0)], "HCI inquiry completion encoder")
    require(event(pair) == complete(0x0402), "HCI cancel acknowledgement")
    internal(0x0402)
    for cpu in pair.both:
        require(not cpu.events, "Internal inquiry completion uses the Classic event buffer")
    require(event(pair) == b"\1\1\0", "Internal inquiry completion")
    return pair.results()
