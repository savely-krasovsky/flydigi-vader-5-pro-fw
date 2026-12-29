"""BR/EDR clock domains, sniff intervals and LMP negotiation."""

from itertools import product

from addresses import at, field
from machine import require
from test_diff_baseband_commands import complete
from test_diff_classic_clock import CLOCK
from test_diff_discovery import CONNECTIONS, DATA, PEER, DiscoveryPort, command, event
from test_diff_discovery import setup as discovery_setup
from test_diff_exchange import FRAMES, radio_frame

SNIFF = at("primary_sniff")
FIRST, SECOND = CONNECTIONS, at("connections", "[1]")
LINKS = 0x18C00


def classic(path, index=0):
    """A field of one of the two BR/EDR connections."""
    return at("connections", f"[{index}].{path}")


def radio_link(path, index=0):
    """A field of the RadioLink that the test gives to that connection."""
    return LINKS + 320*index + field(f"RadioLink.{path}")


def setup(elf, app, port=DiscoveryPort):
    pair = discovery_setup(elf, app, port)
    pair.windows += ((LINKS, 1024), (SNIFF, 8), (DATA, 256))
    for i in range(2):
        for cpu in pair.both:
            cpu.write(classic("handle", i), "H", 8+i)
            cpu.write(classic("link", i), "I", LINKS + 320*i)
            cpu.write(radio_link("frame", i), "I", FRAMES+180*i)
            cpu.store(radio_link("address", i), PEER[::-1] if i else PEER)
            for queue in ("received", "control", "user"):
                head = radio_link(queue, i)
                cpu.write(head, "II", head, head)
            cpu.write(radio_link("mode_flags", i), "B", 4)
    return pair


def pop(pair, link=LINKS):
    packet = pair.call("transmit_front", link + field("RadioLink.control"), result=True)
    if not packet:
        return None
    length, = pair.factory.read(packet + field("TransmitPacket.length"), "H")
    data = pair.rebuilt.load(packet + field("TransmitPacket.data"), length)
    require(data == pair.factory.load(packet + field("TransmitPacket.data"), length),
            "Outgoing LMP packet")
    pair.call("transmit_release", packet)
    return data


def replace_window(cpu, connection, original, interval):
    cpu.store(DATA, cpu.load(original, 32))
    cpu.write(DATA + field("SniffConnection.timing"), "B", 0)
    cpu.write(DATA + field("SniffConnection.offset"), "HH", 0, interval)

    def replace(address, width, write, value):
        if address == CLOCK and not write:
            cpu.write(connection + field("LmpConnection.sniff"), "I", DATA)
        return cpu.mmio(address, width, write, value)

    cpu.cpu.set_mmio(replace)


def test_sniff(elf, app):
    pair = setup(elf, app)
    for now, shift in product((0, 1, 0x4000000, 0x7ffffff), (0, 1, 17, -30, -1, 0x7fffffe)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(radio_frame("clock_offset_low"), "I", shift & 0xffffffff)
        for dst, native in product((0, DATA+8), (0, DATA+12)):
            pair.call("radio_link_clocks", LINKS, dst, native)
        value = pair.call("radio_link_clock", LINKS, result=True)
        require(value == ((now+shift) & 0x7ffffff), "Piconet clock")
        pair.call("radio_link_clocks", LINKS, DATA+8, DATA+8)
        require(pair.factory.read(DATA+8, "I") == (now,), "Native clock stored last")
    # The controller adjusts only one wrap, even for out-of-range offsets.
    for shift in (-0x80000000, -0x8000001, -0x8000000, 0x8000000, 0x10000000, 0x7fffffff):
        for cpu in pair.both:
            cpu.regs[CLOCK] = 0
            cpu.write(radio_frame("clock_offset_low"), "I", shift & 0xffffffff)
        value = pair.call("radio_link_clock", LINKS, result=True)
        adjusted = shift + (0x8000000 if shift < 0 else -0x8000000)
        require(value == (adjusted & 0xffffffff), "Single clock wrap")
    for cpu in pair.both:
        cpu.regs[CLOCK] = 0
        cpu.write(radio_frame("clock_offset_low"), "I", 0)
    require(not pair.call("sniff_primary", FIRST, result=True), "No primary window")
    for connection in (FIRST, SECOND):
        ptr = pair.call("sniff_open", connection, result=True)
        require(ptr and ptr == pair.call("sniff_open", connection, result=True),
                "Repeated sniff allocation")
        pair.windows += ((ptr, 32),)
        primary = pair.call("sniff_primary", connection, result=True)
        require(primary == int(connection == FIRST), "First sniff link")
    require(pair.factory.read(at("baseband", "timers_used"), "B") == (3,), "Two dedicated timers")
    a, = pair.factory.read(classic("sniff"), "I")
    b, = pair.factory.read(classic("sniff", 1), "I")
    for cpu in pair.both:
        cpu.write(a + field("SniffConnection.offset"), "HH", 5, 128)
        cpu.write(b + field("SniffConnection.offset"), "HH", 5, 130)
    delay = pair.call("sniff_separation", FIRST, SECOND, result=True)
    require(delay == 0, "Different sniff periods do not request an anchor shift")
    # The wrapped anchor can exceed 16 bits even though the interval cannot.
    for interval in (32, 64, 100, 150, 800, 0xfffe):
        for delta in (-65, -64, -36, -35, -1, 0, 1, 5, 32, 35, 36, 64, 65):
            for phase in (0, 1, interval//2, interval-1):
                for cpu in pair.both:
                    cpu.write(a + field("SniffConnection.offset"), "HH", phase, interval)
                    cpu.write(b + field("SniffConnection.offset"), "HH", (phase+delta) % interval,
                              interval)
                anchor = pair.call("sniff_next", FIRST, result=True)
                require(anchor == phase, "Next anchor at clock zero")
                delay = pair.call("sniff_separation", FIRST, SECOND, result=True)
                gap = phase - (phase+delta) % interval
                if abs(gap) > interval // 2:
                    gap += interval if gap < 0 else -interval
                expected = 64+gap if abs(gap) < 36 else 0
                require(delay == expected, f"Sniff separation {interval}, {delta}, {phase}")
    # While sampling both clocks, keep using the original first interval.
    for cpu in pair.both:
        cpu.write(a + field("SniffConnection.offset"), "HH", 1, 128)
        cpu.write(b + field("SniffConnection.offset"), "HH", 112, 128)
        replace_window(cpu, FIRST, a, 320)
    delay = pair.call("sniff_separation", FIRST, SECOND, result=True)
    require(delay == 81, "Separation across the original 128-slot boundary")
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.write(classic("sniff"), "I", a)
    counts, coverage = pair.results()

    # Deny storage for a second window. The first remains attached and
    # no timer or secondary owner may be published before the assertion.
    from test_diff_classic_faults import deny_malloc, halt

    pair = setup(elf, app, DiscoveryPort)
    first = pair.call("sniff_open", FIRST, result=True)
    require(first and pair.factory.read(at("baseband", "timers_used"), "B") == (1,),
            "Primary sniff timer")
    snapshots = [cpu.load(first, 32) for cpu in pair.both]
    deny_malloc(pair)
    halt(pair, "sniff_open", SECOND)
    for cpu, before in zip(pair.both, snapshots, strict=True):
        require(cpu.events == [32] and cpu.read(classic("sniff", 1), "I") == (0,) and
                cpu.read(at("baseband", "timers_used"), "B") == (1,),
                "No second sniff timer on allocation failure")
        require(cpu.read(classic("sniff"), "I") == (cpu.at(first),) and
                cpu.load(first, 32) == before and
                cpu.read(SNIFF, "II") == (cpu.at(FIRST), 0), "Preserve the primary sniff window")
    extra, visited = pair.results()
    counts.update(extra)
    coverage.update(visited)
    return counts, coverage


def test_requests(elf, app):
    pair = setup(elf, app)
    pair.call("sniff_request", 0, 64, 1, 0)
    # The local mode can outlive the window while an exit is in flight.
    for cpu in pair.both:
        cpu.write(classic("mode"), "B", 2)
    pair.call("sniff_exit", FIRST)
    require(pair.factory.read(classic("mode"), "B") == (0,), "No sniff window left to close")
    require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Exit to active mode")
    for policy in range(256):
        for cpu in pair.both:
            cpu.write(classic("policy"), "B", policy)
        allowed = pair.call("sniff_allowed", FIRST, result=True)
        require(allowed == int(bool(policy & 4)), "Sniff policy returns a byte flag")
    for policy, mode, flags in product((0, 4), (0, 2), (0, 8)):
        for cpu in pair.both:
            cpu.write(classic("policy"), "B", policy)
            cpu.write(classic("mode"), "B", mode)
            cpu.write(classic("state"), "I", flags)
        pair.call("sniff_request", FIRST, 64, 5, 6)
        if not policy or mode or flags:
            reply = event(pair)
            require(reply == bytes([20, 6, 0 if policy else 12, 8, 0, mode, 0, 0]), "Mode change")
        else:
            require(pop(pair) == bytes.fromhex("2e 00 0000 4000 0500 0600"), "Sniff request")
    for cpu in pair.both:
        cpu.write(classic("mode"), "B", 0)
        cpu.write(classic("state"), "I", 0)
        cpu.write(classic("policy", 1), "B", 4)
    pair.call("sniff_request", FIRST, 800, 0x123, 0x134)
    require(pop(pair) == bytes.fromhex("2e 00 0000 2003 2301 3401"), "Full-width sniff parameters")
    # A remote transaction cannot replace a locally initiated proposal.
    for cpu in pair.both:
        cpu.write(FIRST, "B", 1)
        cpu.write(DATA, "BHHHH", 0, 7, 128, 2, 1)
    pair.call("sniff_peer_request", FIRST, DATA)
    require(pop(pair) == bytes([9, 23, 12]), "Remote takeover rejected")
    for interval in (80, 799, 800, 801, 0xffff):
        for now in (0, 0x4000000, 0x7ffffff):
            for cpu in pair.both:
                cpu.regs[CLOCK] = now
            for i, connection in enumerate((FIRST, SECOND)):
                pair.call("sniff_request", connection, interval, 3, 4)
                payload = pop(pair, LINKS+320*i)
                require(payload and int.from_bytes(payload[4:6], "little") == min(interval, 800),
                        "Sniff interval limit")
    state, = pair.factory.read(classic("sniff"), "I")
    other, = pair.factory.read(classic("sniff", 1), "I")
    for cpu in pair.both:
        cpu.regs[CLOCK] = 0
        cpu.write(state + field("SniffConnection.timing"), "B", 0)
        cpu.write(state + field("SniffConnection.offset"), "HH", 64, 128)
    pair.call("sniff_request", SECOND, 128, 3, 4)
    require(pop(pair, LINKS+320) == bytes.fromhex("2e 00 0000 8000 0300 0400"),
            "Anchors half an interval apart need no shift")
    # The request is composed in the original window, but the interval
    # comparison uses the owner visible after reading the piconet clock.
    for cpu in pair.both:
        cpu.write(state + field("SniffConnection.offset"), "HH", 0, 128)
        replace_window(cpu, SECOND, other, 128)
    pair.call("sniff_request", SECOND, 96, 3, 4)
    require(pop(pair, LINKS+320) == bytes.fromhex("2e 00 4000 6000 0300 0400"),
            "Counterproposal uses the updated owner")
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.write(classic("sniff", 1), "I", other)

    for flags in (0, 1, 4, 8, 16, 32, 128):
        for cpu in pair.both:
            cpu.write(classic("mode"), "B", 2)
            cpu.write(state, "B", flags)
        pair.call("sniff_exit", FIRST)
        require(pop(pair) == (None if flags & 0x19 else b"\x30"), "Unsniff request")
    return pair.results()


def test_policy(elf, app):
    pair = setup(elf, app)
    for address, expected in ((None, FIRST), (PEER, FIRST), (PEER[::-1], SECOND), (bytes(6), 0)):
        if address:
            for cpu in pair.both:
                cpu.store(DATA, address)
        result = pair.call("lmp_by_address", DATA if address else 0, result=True)
        require(result == expected, "Connection by address")
    silent = {5, 6, 16, 17}
    for index in range(19):
        opcode = 0x0800 + index
        fields = PEER+b"\0" if index == 11 else b"\x08\x00" + bytes(range(2, 20))
        command(pair, opcode, fields)
        if index in silent:
            require(not event(pair), "Silent policy command")
        elif index in (3, 4, 7, 11):
            require(event(pair) == bytes([15, 4, 0, 1, index, 8]), "Command status")
            reply = event(pair)
            require(reply and reply[0] == {3: 20, 4: 20, 7: 1, 11: 18}[index], "Policy event")
        elif index in (9, 12, 13, 14, 15):
            require(event(pair)[0] == 14, "Policy completion")
        else:
            complete(pair, opcode, status=1)
    # QoS returns the four little-endian parameters verbatim. Its event
    # code is 1 here, even though standard HCI assigns QoS Setup Complete 13.
    qos = bytes.fromhex("0001 34120000 78560000 bc9a0000 f0de0000")
    command(pair, 0x0807, b"\x08\xf0"+qos)
    require(event(pair) == bytes.fromhex("0f 04 00 01 07 08"), "QoS command status")
    require(event(pair) == bytes.fromhex("01 15 00 08 00")+qos, "QoS reply and handle mask")

    for opcode in (0x0803, 0x0804):
        for cpu in pair.both:
            cpu.store(DATA, bytes.fromhex("0a00 8000 2000 0200 0300"))
        handled = pair.call("classic_link_policy", opcode, DATA, result=True)
        require(handled == 1 and event(pair) is None, "Missing sniff link is silent")

    for handle in (8, 9, 10, 0xf008, 0x7fff):
        short = (handle & 0xfff).to_bytes(2, "little")
        value = handle.to_bytes(2, "little")
        command(pair, 0x080d, value+b"\x04\x01")
        present = handle & 0xfff in (8, 9)
        complete(pair, 0x080d, short, 0 if present else 12)
        command(pair, 0x080c, value)
        complete(pair, 0x080c, short+bytes([4 if present else 0]), 0 if present else 12)
        command(pair, 0x0809, value)
        complete(pair, 0x0809, short+b"\0", 0 if present else 12)
    for cpu in pair.both:
        cpu.write(radio_link("link_flags"), "B", 8)
    command(pair, 0x0809, b"\x08\0")
    complete(pair, 0x0809, b"\x08\0\1")
    for cpu in pair.both:
        cpu.write(radio_link("link_flags"), "B", 0)
    command(pair, 0x0803, bytes.fromhex("0800 8000 2000 0200 0300"))
    require(event(pair) == bytes.fromhex("0f 04 00 01 03 08"), "Sniff command status")
    require(pop(pair) == bytes.fromhex("2e 00 0000 8000 0200 0300"), "Queued LMP sniff")
    command(pair, 0x080b, PEER+b"\1")
    require(event(pair) == bytes.fromhex("0f 04 00 01 0b 08"), "Role change status")
    require(pair.factory.read(classic("switch_role"), "B") == (1,), "Deferred role change")
    return pair.results()
