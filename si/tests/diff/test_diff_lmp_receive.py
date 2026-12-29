"""The shared LMP decoder, including transaction IDs and vendor commands."""

from binascii import crc_hqx
from struct import pack

from addresses import at, field, size
from machine import MEMCPY, MEMSET, STRLEN, require
from test_diff_classic_clock import CLOCK, SLOTS
from test_diff_discovery import DATA, PEER, DiscoveryPort, event, setup
from test_diff_exchange import TRIM
from test_diff_lmp_event import notify
from test_diff_lmp_release import connected, delays
from test_diff_radio import CONFIG
from test_diff_radio_link import open_link
from test_diff_sniff import FIRST, SECOND, classic, pop

VENDOR = at("lmp_calibrating")
# The payload of the ReceivePacket at DATA.
PDU = DATA + field("ReceivePacket.data")


def receive(pair, pdu, packet=DATA):
    for cpu in pair.both:
        cpu.write(DATA + field("ReceivePacket.length"), "H", len(pdu))
        cpu.store(PDU, pdu.ljust(17, b"\0"))
        cpu.store(DATA+80, bytes(3))
    try:
        pair.call("lmp_decode", FIRST, packet, DATA+80, DATA+81, DATA+82, budget=150000)
    except AssertionError as error:
        raise AssertionError(f"Packet {pdu.hex()}: {error}") from error
    require(pair.factory.read(FIRST, "B") == (pdu[0] & 1,), "Transaction ID")
    return pair.factory.read(DATA+80, "BBB")


def test_lmp_receive(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    for transaction in (0, 1):
        for opcode in (0, 2, 6, 8, 10, 12, 16, 18, 28, 30, 32, 36, 38, 46, 48, 62, 64, 66, 68,
                       70, 72, 74, 76, 78, 80, 84, 88, 90, 92, 94, 96, 110, 114, 116, 120, 122,
                       130, 248, 250):
            pdu = bytes([opcode | transaction])+bytes(range(16))
            receive(pair, pdu)
            pop(pair, link)
            event(pair)
        for opcode in (20, 26, 40, 42, 44, 50, 52, 54, 56, 58, 60, 82, 100, 106, 108, 118, 132,
                       134, 164, 226, 246):
            receive(pair, bytes([opcode | transaction]))
            require(pop(pair, link) == bytes([8 | transaction, opcode//2, 26]), "Unknown opcode")
    # A remote initiator may request the supported key sizes. The same
    # request from a responder receives a feature-not-supported reply.
    for role, transaction, reply in ((1, 0, (118, 255, 255)), (0, 1, (9, 58, 26))):
        for cpu in pair.both:
            cpu.write(classic("role"), "B", role)
        receive(pair, bytes([116 | transaction]))
        require(pop(pair, link) == bytes(reply), "Role-specific key size mask")
    for reason in (8, 19, 34, 5):
        receive(pair, bytes([14, reason]))
        delays(pair, 20)
    return pair.results()


def test_limits(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(CONFIG, "H", 9)
        cpu.write(link + field("RadioLink.power"), "BB", 0, 1)
        cpu.write(classic("handle", 1), "H", 11)
    pair.call("lmp_esco_open", SECOND, result=True)

    # The other link reserves synchronous slots. An unsolicited increase
    # gets a new local limit. A request gets the peer transaction bit.
    for transaction in (0, 1):
        receive(pair, bytes((90 | transaction, 5)))
        require(pop(pair, link) == bytes((90, 1)), "Reassert one slot in a local transaction")
        receive(pair, bytes((92 | transaction, 5)))
        require(pop(pair, link) == bytes((8 | transaction, 46, 30)), "Reject five slots")
        require(pair.factory.read(link + field("RadioLink.max_slots"), "B") == (1,),
                "Keep one slot during eSCO")

        receive(pair, bytes((64 | transaction,)))
        require(pop(pair, link) == bytes((68 | transaction,)), "Report the minimum power")
        require(pair.factory.read(link + field("RadioLink.power"), "B") == (0,),
                "Minimum power retained")

    pair.call("lmp_esco_close", SECOND, 0)
    receive(pair, bytes((92, 5)))
    require(pop(pair, link) == bytes((6, 46)), "Accept five slots after voice release")
    require(pair.factory.read(link + field("RadioLink.max_slots"), "B") == (5,),
            "Five slots on the ACL link")

    pair.call("radio_sniff_init")
    for cpu in pair.both:
        cpu.write(classic("policy"), "B", 4)
    receive(pair, pack("<BBHHHH", 47, 2, 7, 128, 2, 1))
    require(pop(pair, link) == bytes((7, 23)), "Accept the peer sniff interval")
    require(event(pair) == bytes.fromhex("14 06 00 0800 02 8000"), "Sniff mode active")
    receive(pair, bytes((113,)))
    delays(pair, 20)
    require(pop(pair, link) == bytes((9, 56, 30)), "Reject test activation")
    require(pop(pair, link) == bytes((14, 19)), "Detach after the rejection")
    return pair.results()


def test_host_request(elf, app):
    pair, _ = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(classic("role"), "B", 1)
    receive(pair, bytes((102,)))
    require(event(pair) == bytes((249, 1, 0)), "Host connection request on the responding side")

    class UnexpectedRole(Exception):
        pass

    def stop(*_):
        raise UnexpectedRole

    # The initiator still updates the state and notifies the host before
    # the role check. Stop at the firmware assertion on both machines.
    for cpu in pair.both:
        cpu.write(classic("role"), "B", 0)
        cpu.write(classic("state"), "I", 2)
        cpu.write(PDU, "B", 102)
        cpu.hook(cpu.symbols["cpu_assert_debug"], stop)
        try:
            cpu.call(cpu.symbols["lmp_decode"], FIRST, DATA, DATA+80,
                     DATA+81, DATA+82, budget=150000)
        except UnexpectedRole:
            continue
        raise AssertionError("Host connection request in the initiating role did not assert")
    pair.check("Unexpected host request")
    require(pair.factory.read(classic("state"), "I") == (3,),
            "Set connecting without losing connected")
    require(event(pair) == bytes((249, 1, 0)), "Notify the host before the assertion")
    return pair.results()


def test_switch_conflict(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    open_link(pair, 1, 1)
    pair.call("lmp_role_open", FIRST)
    change = pair.read_pointer(classic("role_switch"))
    pair.windows += ((change, size("RoleSwitch")),)
    slot = pair.call("slot_timer_allocate", result=True)
    for cpu in pair.both:
        cpu.write(change + field("RoleSwitch.timer"), "B", slot)
        cpu.write(classic("role"), "B", 1)
        cpu.write(classic("state"), "I", 2)
    receive(pair, bytes((8, 19, 33)))
    delays(pair, 20)
    require(pair.factory.read(change + field("RoleSwitch.state"), "BBxxB") == (3, 255, 1),
            "Release failed switch timer")
    require(pop(pair, link) == bytes((15, 19)), "Detach when the other link is active")
    require(event(pair) is None, "No role change notification on the detach path")
    return pair.results()


def test_extended(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    for page in (0, 1, 2):
        features = bytes(range(page, 8+page))
        pdu = bytes([255, 3, page, 2])+features
        require(receive(pair, pdu) == (254, 3, 0), "Feature request page")
        expected = bytes([255, 4, page, 2])+pair.factory.load(at("hci_info", f"features[{page}]"),
                                                              8)
        require(pop(pair, link) == expected, "Local extended features")
        for cpu in pair.both:
            cpu.write(classic("state"), "I", 0)
        receive(pair, bytes([255, 4, page, 2])+features)
        if page:
            require(event(pair) ==
                    b"\x3d\x0e"+PEER+pair.factory.load(classic("extended_features"), 8),
                    "Remote feature event")
    for kind in (0, 1):
        receive(pair, bytes([254, 11, kind]))
        expected = bytes([254, 1, 127, 11]) if kind else bytes([254, 2, 127, 11, 30])
        require(pop(pair, link) == expected, "Packet type table")
    for request in (9, 11, 12, 25):
        reads = [0, 0, 1, 3, 3] + ([4] if request in (12, 25) else [])
        check_command_reads(pair, [254, 2, 127, request, 7], reads)
        event(pair)
    for opcode in (1, 2):
        for request in (11, 12, 13, 25):
            require(receive(pair, bytes([254, opcode, 127, request, 7])) == (254, opcode, request),
                    "Extended response")
            event(pair)
    for opcode in (0, *range(5, 11), *range(13, 25), *range(26, 35), 255):
        receive(pair, bytes([254, opcode]))
        pop(pair, link)
    receive(pair, bytes([255, 25, 2, 0, 5]))
    require(event(pair) == b"\x32\x09"+PEER+bytes([2, 0, 5]), "Remote IO capability")
    require(event(pair) == b"\x31\x06"+PEER, "Local IO capability request")
    pairing = pair.read_pointer(classic("pairing"))
    require(pairing != 0, "Pairing state")
    # The controller reports the fields it saved before clearing the old
    # protocol and passkey position, even for overlapping input.
    for offset in (field("PairingState.local_key[8]"), field("PairingState.protocol")):
        for cpu in pair.both:
            cpu.store(pairing + field("PairingState.remote_capability"), b"\xff"*4)
            cpu.store(pairing + field("PairingState.protocol"), b"\xff"*2)
            cpu.store(pairing+offset, bytes([3, 1, 4]))
        pair.call("lmp_receive_capability", FIRST, pairing+offset)
        require(pair.factory.load(pairing + field("PairingState.remote_capability"), 4) ==
                bytes([3, 1, 4, 0]), "Saved IO fields")
        require(pair.factory.load(pairing + field("PairingState.protocol"), 2) == bytes(2),
                "Reset pairing progress")
        require(event(pair) == b"\x32\x09"+PEER+bytes([3, 1, 4]), "Saved IO capability event")
    for opcode in (126, 128):
        receive(pair, bytes([opcode])+bytes(range(16)))
    return pair.results()


def test_power_step(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    active = open_link(pair, 1, 0)
    # The power service normally returns 0..2. Supply extra bits to check
    # the width used by the decoder, then move the link before the reply.
    for transaction in (0, 1):
        for status in (0, 1, 2, 0x101, 0xffffff01, 0xffffff00):
            for cpu in pair.both:
                cpu.write(classic("link"), "I", link)

                def decrease(current, relative, level, unused, m=cpu):
                    require((current, relative, level) == (link, 1, 0xffffffff),
                            "Signed relative power decrease")
                    m.write(classic("link"), "I", active)
                    return status

                cpu.hook(cpu.symbols["radio_set_power"], decrease)
            receive(pair, bytes([64 | transaction, 0]))
            expected = bytes([68 | transaction]) if status & 255 == 1 else None
            require(pop(pair, active) == expected, "Minimum power status on the current link")
            require(pop(pair, link) is None, "No stale power reply")
    return pair.results()


def test_test_control(elf, app):
    # Observe link pointer reloads at the allocation and ROM fill boundaries.
    # These substitutions probe the call contract with interrupts masked.
    pair, link = connected(elf, app, DiscoveryPort)
    other = open_link(pair, 1, 0)
    length = size("TestMode")
    original, replacement = [pair.call("lmp_malloc", length, result=True) for _ in range(2)]
    data = bytes(range(1, 10))
    decoded = bytes(value ^ 0x55 for value in data)
    for change in ("allocation", "clear", "reuse"):
        for cpu in pair.both:
            cpu.write(classic("link"), "I", link)
            cpu.write(link + field("RadioLink.test"), "I", original if change == "reuse" else 0)
            cpu.write(other + field("RadioLink.test"), "I", replacement)
            cpu.store(original, b"\xa5"*length)
            cpu.store(replacement, b"\x5a"*length)

            def allocate(count, *_, m=cpu):
                require(count == length and change != "reuse", "Allocate the test control block")
                if change == "allocation":
                    m.write(classic("link"), "I", other)
                return m.at(original)

            def clear(dst, value, count, unused, m=cpu):
                result = m.fill(dst, value, count, unused)
                if dst == m.at(original):
                    require((count, value) == (length, 0), "Clear the selected test block")
                    if change != "allocation":
                        m.write(classic("link"), "I", other)
                return result

            cpu.hook(cpu.symbols["lmp_malloc"], allocate)
            cpu.hook(MEMSET, clear)
        receive(pair, bytes([115])+data)
        for cpu in pair.both:
            allocating = change == "allocation"
            require(cpu.read(link + field("RadioLink.test"), "I") ==
                    (0 if allocating else cpu.at(original),),
                    "Original test control owner")
            require(cpu.read(other + field("RadioLink.test"), "I") ==
                    (cpu.at(original if allocating else replacement),),
                    "Allocation follows the active link")
            blank = decoded[:7] + b"\0" + decoded[7:] + bytes(26)
            live = decoded[:7] + b"\x5a" + decoded[7:] + b"\0" + b"\x5a"*25
            require(cpu.load(original, length) == (blank if allocating else bytes(length)),
                    "Initial block cleared before decoding")
            require(cpu.load(replacement, length) == (b"\x5a"*length if allocating else live),
                    "Active test fields after the clear")
        require(pop(pair, other) == bytes([7, 57]), "Accept test control on the active link")
    return pair.results()


def test_feature_handoff(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    # A page number is sampled twice. Change it after the ROM copy so
    # the remote destination and the page sent back can be distinguished.
    for page, reply in ((0, 2), (1, 0), (2, 1)):
        features = bytes(range(0x20+page, 0x28+page))
        # The pages of the peer follow each other in the connection.
        destination = classic("features")+8*page
        for cpu in pair.both:
            def copy(dst, src, size, unused, m=cpu):
                value = m.copy(dst, src, size, unused)
                if src == PDU+4:
                    require((dst, size) == (m.at(destination), 8),
                            "Copy to the original feature page")
                    m.write(PDU+2, "B", reply)
                return value

            cpu.hook(MEMCPY, copy)
        receive(pair, bytes((255, 3, page, 2))+features)
        require(pair.factory.load(destination, 8) == features, "Remote feature page retained")
        for cpu in pair.both:
            cpu.hook(MEMCPY, cpu.copy)
            require(cpu.read(PDU+2, "B") == (reply,), "Page changed during copy")
        expected = bytes((255, 4, reply, 2))+pair.factory.load(at("hci_info", f"features[{reply}]"),
                                                               8)
        require(pop(pair, link) == expected, "Reply from the current local page")
    return pair.results()


def check_command_reads(pair, pdu, expected, *, pending=None):
    # Mirror the packet through the I/O callback. ROM memcpy reads the same
    # bytes directly from RAM and records the point at which the copy occurs.
    packet = 0x30000
    for cpu in pair.both:
        def observe(address, width, write, value, cpu=cpu):
            offset = address - packet - field("ReceivePacket.data")
            if not 0 <= offset < 17:
                return cpu.mmio(address, width, write, value)
            require(not write and width == 1, "Control byte read")
            cpu.events.append(("byte", offset))
            if pending is not None:
                require(cpu.read(VENDOR, "B") == (pending,), "Calibration command publication")
            return cpu.read(PDU+offset, "B")[0]

        def copy(dst, src, length, arg, cpu=cpu):
            if src == packet + field("ReceivePacket.data") + 3:
                require(length == 14, "Name fragment size")
                cpu.events.append(("byte", "copy"))
                src = PDU+3
            return cpu.copy(dst, src, length, arg)

        cpu.cpu.set_mmio(observe)
        cpu.hook(MEMCPY, copy)
    receive(pair, bytes(pdu), packet)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.hook(MEMCPY, cpu.copy)
        observed = [entry[1] for entry in cpu.events if entry[0] == "byte"]
        require(observed == expected, f"Decode {pdu} at {observed}")


def check_calibration(pair, link):
    for interrupted, delta in ((False, 27), (True, -27)):
        correction = delta.to_bytes(4, "little", signed=True)
        for cpu in pair.both:
            cpu.write(at("radio_config", "oscillator_offset"), "hB", 0, 0)
            cpu.regs[TRIM] = 27 << 13

            def persist(key, src, size, _, cpu=cpu):
                cpu.events.append(("store", key, cpu.load(src, size)))
                return size

            cpu.hook(cpu.symbols["records_write"], persist)

        receive(pair, bytes([252, 120]))
        require(pop(pair, link) == bytes([252, 1, 126, 120]), "Request trim notification")
        check_command_reads(pair, bytes([252, 99])+correction, [0, 0, 1, 2, 3, 5, 4], pending=0)
        require(pop(pair, link) == bytes([252, 1, 126, 99]), "Accept correction")
        for cpu in pair.both:
            require(cpu.read(VENDOR, "B") == (1,), "Pending trim")
            require(cpu.read(at("radio_config", "oscillator_offset"), "h") == (delta,),
                    "Signed trim adjustment")

            # A synthetic status change during the trim report cancels
            # the record write without suppressing the notification.
            def complete(address, width, write, value, cpu=cpu):
                if address == TRIM and not write and interrupted:
                    cpu.write(PDU+2, "B", 1)
                return cpu.mmio(address, width, write, value)

            cpu.cpu.set_mmio(complete)
        receive(pair, bytes([252, 3, 0]))
        record = crc_hqx(correction, 0).to_bytes(2, "little") + correction
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            require(cpu.read(VENDOR, "B") == (int(not interrupted),), "Calibration state")
            stores = [e for e in cpu.events if e[0] == "store"]
            require(stores == ([] if interrupted else [("store", 110, record)]), "Trim persistence")
        require(pop(pair, link) == bytes([252, 1, 126, 3]), "Complete calibration")
        require(event(pair) == bytes([251, 2, 27, 0]), "Measured trim")
        if not interrupted:
            for status in (0, 1):
                receive(pair, bytes([252, 3, status]))
                for cpu in pair.both:
                    stores = [e for e in cpu.events if e[0] == "store"]
                    require(stores == ([] if status else [("store", 110, record)]), "Repeat save")
                    require(cpu.read(VENDOR, "B") == (1-status,), "Stop calibration")
                require(pop(pair, link) == bytes([252, 1, 126, 3]), "Acknowledge trim")
                require(event(pair) is None, "Only the requested report is sent")


def test_vendor(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    updates = at("lmp_update_flags")
    pair.windows += ((VENDOR, 1), (updates, 4))
    # A vendor ACK sets just the update bit, independently of calibration.
    for reason, initial in ((101, 0), (102, 0x81000000), (102, 0xffffffff), (103, 0x10000)):
        for cpu in pair.both:
            cpu.write(VENDOR, "B", 1)
            cpu.write(updates, "I", initial)
        check_command_reads(pair, [253, 1, 126, reason], [0, 0, 1, 3, 3])
        flags = initial | 2 if reason == 102 else initial
        for cpu in pair.both:
            require(cpu.read(VENDOR, "B") == (1,) and cpu.read(updates, "I") == (flags,),
                    "Vendor update acknowledgement")
            cpu.write(VENDOR, "B", 0)
            cpu.write(updates, "I", 0)
    check_command_reads(pair, [254, 1, 127, 11], [0, 0, 1, 3, 3])
    check_command_reads(pair, [90, 3], [0, 0, 1])
    check_command_reads(pair, [76, 5, 7, 8, 9, 11], [0, 0, 1, 3, 2, 5, 4])
    require(event(pair) == bytes.fromhex("0c 08 00 0800 05 0708 090b"), "Remote version words")
    for opcode in (1, 2, 3, 100, 101, 102, 103, 105, 120, 3, 121):
        receive(pair, bytes([253, opcode, 0, 102]))
        pop(pair, link)
        event(pair)
    check_calibration(pair, link)
    for calibrated in (0, 1):
        for cpu in pair.both:
            cpu.write(at("radio_config", "calibrated"), "B", calibrated)
        receive(pair, bytes([252, 99, 27, 0, 0, 0]))
        pop(pair, link)
        receive(pair, bytes([252, 105]))
        pop(pair, link)
    receive(pair, bytes([252, 104, 3]))
    require(event(pair) == bytes([253, 2, 3, 1]), "Vendor update")
    receive(pair, bytes([0, 4, 0, pair.factory.read(at("hci_info", "address_sum"), "B")[0]]))
    require(pop(pair, link) == bytes([1, 4, 0, 0]), "Address sum")
    receive(pair, bytes([0, 0, 50, 21]))
    require(pop(pair, link) == bytes([0, 1, 50, 29])+bytes(6), "Calibration response")
    return pair.results()


def check_name_handoff(pair, link, name):
    # The request offset survives the ROM call. The serializer copies
    # from the live name buffer using the length returned by strlen.
    replacement = b"Controller in pairing mode"
    for cpu in pair.both:
        def measure(address, *_, cpu=cpu):
            require(address == cpu.at(at("classic_device", "name")), "Local name address")
            length = cpu.strlen(address)
            cpu.write(PDU+1, "B", 0)
            cpu.store(address, replacement.ljust(32, b"\0"))
            return length

        cpu.hook(STRLEN, measure)
    try:
        receive(pair, bytes([3, 14]))
    finally:
        for cpu in pair.both:
            cpu.hook(STRLEN, cpu.strlen)
    expected = bytes([5, 14, len(name)])+replacement[14:28].ljust(14, b"\0")
    require(pop(pair, link) == expected, "Name fragment across length lookup")


def test_name(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    address = b"Flydigi Controller 5"
    for cpu in pair.both:
        cpu.store(at("classic_device", "name"), address.ljust(32, b"\0"))
    for offset in (0, 14):
        receive(pair, bytes([3, offset]))
        expected = bytes([5, offset, len(address)])+address[offset:offset+14].ljust(14, b"\0")
        require(pop(pair, link) == expected, "Local name fragment")
    check_name_handoff(pair, link, address)
    for offset in (0, 14, 28):
        fragment = bytes([5, offset, 42])+bytes(range(offset, offset+14))
        if offset == 14:
            check_command_reads(pair, fragment, [0, 0, 1, "copy", 1, 2])
        else:
            receive(pair, fragment)
        if offset < 28:
            require(pop(pair, link) == bytes([3, offset+14]), "Next request")
    require(event(pair) == b"\x07\x47\0"+PEER+bytes(range(42))+bytes(22), "Remote name")
    require(pair.factory.read(classic("remote_name"), "I") == (0,), "Name released")

    def query(pdu, step):
        for cpu in pair.both:
            cpu.write(DATA + field("ReceivePacket.length"), "H", len(pdu))
            cpu.store(PDU, pdu)
        pair.call("lmp_query_name", FIRST, DATA if pdu else 0, 0,
                  result=True, budget=100000)
        require(pair.factory.read(classic("step"), "B") == (step,), f"Name query step {step}")

    # Unknown steps wait for a host command, including the states on
    # either side of the explicit completion step.
    for step in (0, 3, 4, 9, 87, 89, 255):
        for cpu in pair.both:
            cpu.write(classic("step"), "B", step)
        query(b"", step)
        require(not pop(pair, link), "No request from a waiting name query")

    # The dedicated name connection advances only after the matching
    # reply. A partial name remains outstanding until the last fragment.
    for cpu in pair.both:
        cpu.write(classic("step"), "B", 1)
        cpu.write(classic("state"), "I", 1)
    query(b"", 2)
    require(pop(pair, link) == b"\x4e"+pair.factory.load(at("hci_info", "features"), 8),
            "Features requested")
    query(bytes([80])+bytes(range(8)), 6)
    require(pop(pair, link) ==
            bytes([254, 3, 1, 1])+pair.factory.load(at("hci_info", "features[1]"), 8),
            "Extended features requested")
    query(bytes([80])+bytes(range(8)), 6)
    require(not pop(pair, link), "Repeated features do not advance the query")
    query(bytes([254, 4, 1, 1])+bytes(range(8)), 8)
    require(pop(pair, link) == bytes([2, 0]), "First name request")
    query(bytes([4, 0, 20])+address[:14], 8)
    require(pop(pair, link) == bytes([2, 14]), "Next name request")
    query(bytes([4, 14, 20])+address[14:].ljust(14, b"\0"), 0)
    delays(pair, 20)
    require(event(pair) == b"\x07\x47\0"+PEER+address.ljust(64, b"\0"), "Completed query")
    require(pop(pair, link) == bytes([14, 0x13]), "Disconnect after name completion")
    return pair.results()


def test_name_completion(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(classic("step"), "B", 88)
    pair.call("lmp_query_name", FIRST, 0, 0, result=True)
    delays(pair, 20)
    require(pop(pair, link) == bytes([14, 0x13]), "Explicit name completion")
    require(pair.factory.read(classic("step"), "B") == (0,), "Return to idle after detach")

    class ActiveConnection(Exception):
        pass

    def stop(*_):
        raise ActiveConnection

    # Dispatch precedes the stage assertion, even for a name query
    # received after the link has switched to the connected state.
    for cpu in pair.both:
        cpu.write(classic("stage"), "B", 10)
        cpu.write(DATA + field("ReceivePacket.length"), "H", 2)
        cpu.store(PDU, bytes((3, 0)))
        cpu.store(at("classic_device", "name"), b"Vader\0"+bytes(8))
        cpu.hook(cpu.symbols["cpu_assert_debug"], stop)
        try:
            cpu.call(cpu.symbols["lmp_query_name"], FIRST, DATA, 0)
        except ActiveConnection:
            continue
        raise AssertionError("Name query on a connected link did not assert")
    pair.check("Name query after connection")
    require(pop(pair, link) == bytes((5, 0, 5))+b"Vader"+bytes(9),
            "Queue the name response before testing the link stage")
    return pair.results()


def switch_timer_handoff(pair):
    pair.call("lmp_role_close", FIRST)
    pair.call("lmp_role_open", FIRST)
    previous = pair.read_pointer(classic("role_switch"))
    pair.windows += ((previous, size("RoleSwitch")),)
    for cpu in pair.both:
        cpu.write(classic("stage"), "B", 0)
        cpu.write(classic("role"), "B", 0)
        cpu.write(classic("policy"), "B", 1)
        cpu.write(at("hci_info", "features"), "B", 32)

    # Reserve real slots before intercepting allocation. In both directions
    # a new role switch can own the link by the time the allocator returns.
    slots = [pair.call("slot_timer_allocate", result=True) for _ in range(2)]
    instant = 0x01234567
    for slot, pdu in zip(slots, ([39, 0x34, 0x12, 0, 0], [6, 19])):
        for cpu in pair.both:
            cpu.write(classic("role_switch"), "I", 0)
        pair.call("lmp_role_open", FIRST)
        active = pair.read_pointer(classic("role_switch"))
        pair.windows += ((active, size("RoleSwitch")),)
        for cpu in pair.both:
            cpu.regs[CLOCK] = 400
            cpu.write(classic("role_switch"), "I", previous)

            def allocate(*_, cpu=cpu):
                cpu.events.append(("allocate", slot))
                cpu.write(classic("role_switch"), "I", active)
                if pdu[0] == 39:
                    # The switch request samples all four bytes after allocation.
                    cpu.write(PDU+1, "I", instant)
                return slot

            cpu.hook(cpu.symbols["slot_timer_allocate"], allocate)
        if pdu[0] == 39:
            check_command_reads(pair, pdu, [0, 0, 2, 1, 3, 4])
        else:
            receive(pair, bytes(pdu))
        for cpu in pair.both:
            require(cpu.events.count(("allocate", slot)) == 1, "One allocation per role switch")
            require(cpu.read(previous + field("RoleSwitch.timer"), "B") == (255,),
                    "Previous timer untouched")
            require(cpu.read(active + field("RoleSwitch.timer"), "B") == (slot,),
                    "Timer assigned to the current switch")
            require(cpu.read(active + field("RoleSwitch.instant"), "I") ==
                    (instant if pdu[0] == 39 else 0,),
                    "Instant belongs to the active request")
            require(cpu.regs[SLOTS+4+4*slot] == 404, "Role switch after four slots")


def switch_rejection_handoff(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    # Keep three live requests so a slot release and a role notification
    # can independently transfer ownership without recycling old storage.
    owners = []
    for _ in range(3):
        for cpu in pair.both:
            cpu.write(classic("role_switch"), "I", 0)
        pair.call("lmp_role_open", FIRST)
        owner = pair.read_pointer(classic("role_switch"))
        owners.append(owner)
        pair.windows += ((owner, size("RoleSwitch")),)
    complete, active, previous = owners
    slot = pair.call("slot_timer_allocate", result=True)
    for cpu in pair.both:
        cpu.write(classic("role"), "B", 1)
        cpu.write(classic("state"), "I", 2)
        cpu.write(previous + field("RoleSwitch.timer"), "B", slot)
        cpu.write(active + field("RoleSwitch.timer"), "B", slot)

        def release(address, width, write, value, cpu=cpu):
            if address == SLOTS+4+4*slot and write:
                cpu.write(classic("role_switch"), "I", active)
            return cpu.mmio(address, width, write, value)

        def changed(role, owner, status, _, cpu=cpu):
            cpu.events.append(("role", role, owner, status,
                               cpu.read(active + field("RoleSwitch.state"), "BBxxB")))
            cpu.write(classic("role_switch"), "I", complete)

        cpu.cpu.set_mmio(release)
        cpu.hook(cpu.symbols["lmp_role_changed"], changed)
    receive(pair, bytes([8, 19, 33]))
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(("role", 1, link, 33, (3, 255, 1)) in cpu.events, "Report active rejection")
        require(cpu.read(previous + field("RoleSwitch.state"), "BBxxB") == (0, slot, 0),
                "Leave the old request intact")
        require(cpu.read(active + field("RoleSwitch.state"), "BBxxB") == (3, 255, 1),
                "Leave the reported state intact")
        require(cpu.read(complete + field("RoleSwitch.state"), "B") == (4,),
                "Complete the current role request")

    # A rejected host connection does consume the reason byte.
    check_command_reads(pair, [8, 51, 19], [0, 0, 1, 1, 2])
    delays(pair, 20)
    packet = pop(pair, link)
    require(packet == bytes([15, 19]), "Forward the refusal reason with the local role")
    return pair.results()


def complete_during_handoff(pair):
    # The link pointer selects the peer for the completion event. Its
    # handle is read separately before the delay can transfer ownership.
    replacement = open_link(pair, 1, 1)
    for cpu in pair.both:
        cpu.write(classic("role"), "B", 1)
        cpu.write(replacement + field("RadioLink.page_scan"), "B", 2)

        def wait(ticks, *_, cpu=cpu):
            cpu.events.append(("delay", ticks))
            cpu.write(classic("link"), "I", replacement)

        cpu.hook(cpu.symbols["os_time_dly"], wait)
    receive(pair, bytes([98]))
    delays(pair, 1)
    require(event(pair) == b"\x03\x0b\x00\x08\x00"+PEER+b"\x01\x00",
            "Connection complete on the original link")
    require(event(pair) == b"\x20\x07"+PEER[::-1]+b"\x02",
            "Page scan mode on the link active after the delay")


def test_roles(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    for role in (0, 1):
        for cpu in pair.both:
            cpu.write(classic("role"), "B", role)
            cpu.write(classic("policy"), "B", 1)
            cpu.write(classic("stage"), "B", 10)
        if role:
            receive(pair, bytes([102]))
            event(pair)
        for enabled in (0, 32):
            for cpu in pair.both:
                cpu.write(at("hci_info", "features"), "B", enabled)
            receive(pair, bytes([39, 100, 0, 0, 0]))
            pop(pair, link)
            pop(pair, link)
            event(pair)
        receive(pair, bytes([104, 0x34, 0x12]))
        receive(pair, bytes([6, 19]))
        receive(pair, bytes([8, 19, 33]))
        event(pair)
        pop(pair, link)
        pop(pair, link)
        receive(pair, bytes([98]))
        event(pair)
        event(pair)
    for request in (23, 24):
        for cpu in pair.both:
            cpu.write(classic("mode"), "B", 2)
        check_command_reads(pair, [8, request, 30], [0, 0, 1, 1])
        require(pair.factory.read(classic("mode"), "B") == (0,), "Rejected sniff transition")
    switch_timer_handoff(pair)
    complete_during_handoff(pair)
    counts, covered = pair.results()
    calls, reached = switch_rejection_handoff(elf, app)
    return counts + calls, covered | reached


def test_outgoing(elf, app):
    pair = setup(elf, app, DiscoveryPort)
    pair.windows += ((DATA, 128),)
    link = open_link(pair, 0, 0)
    notify(pair, link, 1)
    require(pop(pair, link)[0] == 78, "Outgoing link")

    def process(pdu, command=0):
        for cpu in pair.both:
            cpu.write(DATA + field("ReceivePacket.length"), "H", len(pdu))
            cpu.store(PDU, pdu)
            cpu.write(DATA+64, "I", command)
        pair.call("lmp_process", FIRST, DATA, DATA+64, budget=50000)

    process(bytes([80, 3, 0, 0, 0, 0, 0, 8, 128]), 0x411)
    require(pop(pair, link)[0] == 74, "Read peer version")
    process(bytes([76, 9, 4, 0, 10, 0]))
    require(event(pair) == bytes.fromhex("0c 08 00 3000 09 0400 0a00"), "Version notification")
    require(pop(pair, link)[:4] == bytes([254, 3, 1, 1]), "First extended page")
    process(bytes([254, 4, 1, 2, 1])+bytes(7))
    require(pop(pair, link) == bytes([102]), "Host connection request")
    process(bytes([6, 51]))
    require(event(pair) == bytes([249, 1, 0]), "Connection accepted")
    require(pop(pair, link) == bytes([254, 11, 1]), "EDR table")
    process(bytes([254, 1, 127, 11]))
    require(pop(pair, link) == bytes([94, 250, 10]), "Timing accuracy request")
    process(bytes([96, 50, 5]))
    require(pop(pair, link) == bytes([90, 5]), "Maximum slots")
    require(pop(pair, link) == bytes([92, 5]), "Request five slots")
    process(bytes([6, 46]))
    require(event(pair) == bytes.fromhex("1b 03 3000 05"), "Five slots confirmed")
    require(event(pair) == b"\x17\6"+PEER, "Host key request")
    require(pair.factory.read(classic("step"), "B") == (26,), "Awaiting link key")
    return pair.results()


def test_replies(elf, app):
    pair, link = connected(elf, app, DiscoveryPort)
    pair.call("lmp_cipher_open", FIRST)
    for request in (8, 11, 23, 24, 51, 65):
        for cpu in pair.both:
            cpu.write(classic("state"), "I", 0)
        receive(pair, bytes([9, request, 5]))
        event(pair)
        pop(pair, link)
    for request in (17, 17, 18, 23, 24, 46, 51):
        receive(pair, bytes([7, request]))
        event(pair)
        pop(pair, link)
    return pair.results()
