"""LE control procedure steps, response handling and timer ownership."""

from collections import Counter
from struct import pack

from addresses import at, field, size
from machine import require
from test_diff_ccm import PORT
from test_diff_le import EVENTS, PAYLOAD, SLOTS, expect_le_assert, le_radio, variables
from test_diff_le_adv import PEER, advertising_pair
from test_diff_le_link import link_pair, new_link
from timers import HANDLER, NORMAL, TIMER_RAM, timers

ACTIONS, PACKET = PAYLOAD, PAYLOAD+64
HANDLE = 0x50
PENDING_PDU = field("LeLink.control_packet")


def procedure(link, index, name="actions"):
    """A field of one of the five queued procedures."""
    return link + field(f"LeLink.procedures[{index}].{name}")


def setup(elf, app):
    pair = link_pair(elf, app)
    link = new_link(pair)
    for cpu in pair.both:
        cpu.write(at("hci_info", "event_mask[7]"), "B", 0x20)
        cpu.write(at("le_info"), "B", 0x0C)
        cpu.write(link + field("LeLink.state"), "B", 7)
        cpu.write(link + field("LeLink.instant"), "H", 4)
        cpu.write(PACKET + field("LeReceive.payload"), "9B", 12, 9, 0x34, 0x12, 0x67, 0x45, 6, 7, 8)
    return pair, link


def install(pair, link, actions, step=0):
    index, = pair.factory.read(link + field("LeLink.read"), "B")
    for cpu in pair.both:
        cpu.write(procedure(link, index), "IB", ACTIONS, step)
        cpu.write(ACTIONS, "H"*len(actions), *actions)
        cpu.write(le_radio("block_data"), "BB", 1, 1)
    return index


def test_le_procedure(elf, app):
    pair, link = setup(elf, app)

    def check_result(index):
        require(pair.factory.read(link + field("LeLink.read"), "B") == ((index+1) % 5,),
                "Procedure queue wrap")
        require(pair.factory.read(procedure(link, index), "I") == (0,), "Procedure retained")
        require(pair.factory.events == pair.rebuilt.events, "HCI completion")

    for completion in range(16):
        index = install(pair, link, ((completion << 8) | 255,))
        for cpu in pair.both:
            cpu.write(link + field("LeLink.state"), "B", 7)
        pair.call("le_finish_procedure", link, PACKET, 0, budget=25000)
        check_result(index)
        if completion == 8:
            require(pair.factory.events == [(4, bytes.fromhex("0c080050000934126745"))],
                    "Remote version event")
        if completion in (0, 1, 6, 7):
            event = pair.call("packet_pop", EVENTS, result=True)
            require(event and pair.factory.read(event+2, "B") == (3 if completion < 2 else 4,),
                    "LE procedure subevent")
            pair.call("packet_release", event)

    index = install(pair, link, (0x08ff,))
    pair.call("le_finish_procedure", link, PACKET, 4, budget=25000)
    check_result(index)
    require(pair.factory.events == [(4, bytes.fromhex("0c082250000934126745"))],
            "Remote version timeout keeps the received version fields")

    for cpu in pair.both:
        cpu.write(link + field("LeLink.state"), "B", 7)
    pair.call("le_link_event", link, 3, budget=15000)
    pair.call("le_link_event", link, 4, budget=15000)
    for response in (0x4007, 0x400d, 0x4011, 0x4006):
        index = install(pair, link, (5, 0x4006, 0x8000, 0x0bff))
        pair.call("le_control_action", 5, link, 0)
        for cpu in pair.both:
            cpu.write(PACKET + field("LeReceive.payload"), "BBB", response & 255, 5, 0x1A)
        pair.call("le_control_action", response, link, PACKET)
        if response == 0x4006:
            pair.call("le_control_action", 0x8000, link, 0)
        check_result(index)
        if response != 0x4006:
            require(pair.factory.read(le_radio("block_data"), "BB") == (0, 0), "Early completion")
    pair.call("le_control_action", 0x8000, link, 0)
    pair.call("le_response_expired", 0)
    index = install(pair, link, (2, 0x8000, 0x0eff), 1)
    pair.call("le_start_response_timer", link)
    timer, = timers(pair.factory, NORMAL)
    require(pair.factory.read(timer + field("Timer.callback"), "II") ==
            (at("le_response_expired"), link), "Response callback")
    require(pair.factory.read(timer + field("Timer.interval"), "I") == (40000,),
            "LL timeout interval")
    pair.call("le_response_expired", link, budget=20000)
    check_result(index)
    require(pair.factory.events == [(4, bytes.fromhex("050400500022"))], "Response timeout")
    require(pair.factory.read(link + field("LeLink.response_timer"), "I") == (0,),
            "Response timer not cancelled")
    pair.call("le_close", link, budget=30000)
    return pair.results()


def test_commands(elf, app):
    counts, coverage = Counter(), set()
    for opcode, role, encrypted, table, control in (
        (0x2016, 0, 0, "feature_exchange", 8),
        (0x0406, 1, 0, "terminate_link", 2),
        (0x041D, 0, 0, "version_exchange", 12),
        (0x2019, 0, 0, "start_encryption", None),
        (0x2019, 0, 1, "refresh_encryption", None),
        (0x201A, 1, 1, "refresh_reply", 5),
        (0x201A, 1, 0, "start_reply", 5),
        (0x201B, 1, 0, None, 13),
        (0x2022, 1, 0, "length_exchange", 20),
        (0xF883, 1, 0, None, 0x44),
        (0xF884, 0, 0, None, None),
    ):
        pair, link = setup(elf, app)
        pair.windows += (*variables("hci_info"), (link, size("LeLink")))
        for cpu in pair.both:
            cpu.write(link + field("LeLink.role"), "B", role)
            cpu.write(link + field("LeLink.encrypted"), "B", encrypted)
            cpu.write(link + field("LeLink.length.local_rx"), "H", 251)
            cpu.write(link + field("LeLink.length.local_rx_time"), "H", 2120)
            cpu.write(le_radio("state"), "B", role+6)
            cpu.write(le_radio("tx_limit"), "H", 251)
            cpu.write(ACTIONS, "H", HANDLE+1)
            cpu.store(link + field("LeLink.master_diversifier"), bytes(range(24)))
            # Simulate a completed single-block operation for a key reply.
            cpu.regs.update({PORT+offset: offset for offset in range(0, 28, 4)})
        status = pair.call("le_link_control", opcode, ACTIONS, result=True)
        require(status == 2, "Unknown LE handle")
        body = pack("<HHH", HANDLE, 80, 1000) + bytes(range(22))
        # Host commands can start on an odd byte after the HCI header.
        # The mailbox's hold command instead carries two aligned halfwords.
        parameters = ACTIONS if opcode == 0xF884 else ACTIONS+1
        for cpu in pair.both:
            cpu.store(parameters, body)
        status = pair.call("le_link_control", opcode, parameters,
                           result=True, budget=20000)
        require(status == 0, "Accepted link command")
        require(pair.factory.read(procedure(link, 0), "I") == (at(table) if table else 0,),
                "Procedure selection")
        packet = pair.read_pointer(le_radio("control"))
        if control is not None:
            require(packet != le_radio("control") and
                    pair.factory.read(packet + field("LePacket.payload"), "B") == (control,),
                    "Control packet opcode")
            if control == 20:
                require(pair.factory.load(packet + field("LePacket.payload") + 1, 8) ==
                        pack("<4H", 251, 2120, 80, 1000),
                        "Length request parameters")
        else:
            require(packet == le_radio("control"), "Unexpected control packet")
        if opcode == 0x0406:
            require(pair.factory.load(at("hci_info", "disconnect.handle"), 3) == body[:3],
                    "Disconnect handle and reason")
        if opcode == 0xF884:
            require(pair.factory.read(le_radio("hold"), "H") == (80,), "Hold count")
        status = pair.call("le_link_control", 0x201D, 0, result=True)
        require(status == 1, "Unsupported link command")
        pair.windows = pair.windows[:-1]  # The MMU unmaps the link on close.
        pair.call("le_close", link, budget=30000)
        counts += pair.counts
        coverage.update(pair.factory.coverage())

    class CommandAssertion(Exception):
        pass

    def asserted(*_):
        raise CommandAssertion

    pair, link = setup(elf, app)
    pair.windows += (*variables("le_info"), (link, size("LeLink")))
    for cpu in pair.both:
        cpu.write(ACTIONS, "H", HANDLE)
        cpu.hook("cpu_assert_debug", asserted)
    for opcode, role, state in ((0x2016, 1, 7), (0x2019, 1, 7), (0x201A, 0, 7),
                                (0x201B, 0, 7), (0x2022, 1, 5), (0x0406, 1, 8),
                                (0xF883, 1, 7)):
        parameters = 0 if opcode == 0xF883 else ACTIONS
        for cpu in pair.both:
            cpu.write(link + field("LeLink.state"), "BB", state, role)
            try:
                cpu.call("le_link_control", opcode, parameters)
            except CommandAssertion:
                continue
            raise AssertionError(f"Missing link command assertion for {opcode:#x}")
        pair.check("LE link command assertion")
    require(pair.factory.read(link + field("LeLink.write"), "B") == (0,),
            "Rejected procedure was queued")

    # Capture the payload before the radio takes ownership. The fifth
    # argument to the submitter is the total length including the opcode.
    slot = pair.read_pointer(link)
    features = bytes(range(8))
    for cpu in pair.both:
        def submit(owner, sent, llid, data, machine=cpu):
            length, = machine.read(machine.cpu.get_reg("sp"), "I")
            machine.events.append((machine.origin(owner), sent, llid, data,
                                   machine.load(data, length)))

        cpu.hook("le_send_control", submit)
        cpu.write(link + field("LeLink.handle"), "H", 0xA50)
        cpu.store(at("le_info", "features"), features)
    for role, target, opcode in ((0, 0xA50, 8), (1, 0xA50, 14), (1, HANDLE, None)):
        index = install(pair, link, (8, 0x4009, 0x06FF))
        for cpu in pair.both:
            cpu.write(link + field("LeLink.role"), "B", role)
            cpu.write(at("le_info", "feature_handle"), "H", target)
        pair.call("le_run_procedure", link, PACKET)
        expected = [] if opcode is None else [(slot, 0, 3, link+PENDING_PDU,
                                               bytes([opcode])+features)]
        require(pair.factory.events == pair.rebuilt.events == expected, "Feature request target")
        require(pair.factory.read(procedure(link, index, "step"), "B") == (1,),
                "Outgoing step not consumed")

    # Unlike feature exchange, the vendor request always looks for
    # handle 1. Normal peripheral handles start at 0x50. Supply a link
    # with the reserved handle separately to check the outgoing fields.
    for handle in (HANDLE, 1):
        index = install(pair, link, (0x48, 0x8000, 0x0FFF))
        for cpu in pair.both:
            cpu.write(link + field("LeLink.handle"), "H", handle)
        pair.call("le_run_procedure", link, PACKET)
        expected = [(slot, 0, 3, link+PENDING_PDU, bytes((0x48, 6, 1, 0)))] if handle == 1 else []
        require(pair.factory.events == pair.rebuilt.events == expected, "Vendor request target")
        require(pair.factory.read(procedure(link, index, "step"), "B") == (1,),
                "Vendor step not consumed")

    data = bytes(range(48))
    for cpu in pair.both:
        cpu.store(PACKET, data)
        cpu.store(ACTIONS, b"c47\0")
    for opcode, fields, expected in ((5, 0, b"\x05"), (0x48, ACTIONS, b"\x48"+data[:47])):
        pair.call("le_control_pdu", link, opcode, fields, PACKET)
        require(pair.factory.events == pair.rebuilt.events ==
                [(slot, 0, 3, link+PENDING_PDU, expected)],
                "Control payload length")
    for cpu in pair.both:
        cpu.store(ACTIONS, b"c48\0")
        try:
            cpu.call("le_control_pdu", link, 8, ACTIONS, PACKET)
        except CommandAssertion:
            require(not cpu.events and cpu.load(link+PENDING_PDU, 48) == b"\x48"+data[:47],
                    "Oversize control packet changed the pending payload")
            continue
        raise AssertionError("Missing control packet size assertion")
    pair.check("LE control payload bound")
    counts += pair.counts
    coverage.update(pair.factory.coverage())
    return counts, coverage


def test_queue(elf, app):
    pair, link = setup(elf, app)
    for cpu in pair.both:
        cpu.write(link + field("LeLink.read"), "BB", 3, 3)
        cpu.write(link + field("LeLink.length.tx"), "H", 27)
        cpu.write(le_radio("tx_limit"), "H", 251)
        cpu.write(at("le_info", "length.handle"), "3H", HANDLE, 27, 328)
    lengths = pair.address("length_exchange")
    for _ in range(5):
        pair.call("le_queue_procedure", link, lengths)
    require(pair.factory.read(link + field("LeLink.read"), "BB") == (3, 3), "Five queued requests")
    for index in (3, 4, 0, 1, 2):
        require(pair.factory.read(procedure(link, index), "IB") == (at("length_exchange"), 1),
                "Waiting for response")
        pair.call("le_control_action", 0x4015, link, PACKET)
        pair.call("le_run_procedure", link, PACKET)
    require(pair.factory.read(link + field("LeLink.read"), "BB") == (3, 3), "Drained request ring")

    for response in (0x4007, 0x4011):
        # A response naming a different opcode rewinds the cursor but
        # leaves the active timer and the two radio gates alone.
        index = install(pair, link, (8, 0x4009, 0x0FFF), step=1)
        pair.call("le_start_response_timer", link)
        timer, = pair.factory.read(link + field("LeLink.response_timer"), "I")
        for cpu in pair.both:
            cpu.write(PACKET + field("LeReceive.payload"), "BBB", response & 255, 12, 0x1A)
        pair.call("le_control_action", response, link, PACKET)
        require(pair.factory.read(procedure(link, index), "IB") == (ACTIONS, 0), "Retry cursor")
        require(timer and pair.factory.read(link + field("LeLink.response_timer"), "I") == (timer,),
                "Retry timer")
        require(pair.factory.read(le_radio("block_data"), "BB") == (1, 1), "Retry gates")
        pair.call("le_control_action", 8, link, 0)
        for cpu in pair.both:
            cpu.write(PACKET+26, "B", 8)
        pair.call("le_control_action", response, link, PACKET)
        require(pair.factory.read(procedure(link, index), "I") == (0,), "Retry did not complete")
        require(pair.factory.read(link + field("LeLink.response_timer"), "I") == (0,),
                "Completed retry timer")
        require(pair.factory.read(le_radio("block_data"), "BB") == (0, 0), "Completed retry gates")

    # The callbacks use the original instant even if the command handler
    # changes it. Capture the full argument before the event queue narrows it.
    slot = pair.read_pointer(link)
    for cpu in pair.both:
        def set_instant(owner, action, event, _, machine=cpu):
            machine.events.append(("control", owner, action, event))
            machine.write(link + field("LeLink.instant"), "H", 0xBEEF)

        def at_event(owner, callback, event, _, machine=cpu):
            machine.events.append(("at", owner, callback, event))

        def after_event(owner, callback, event, _, machine=cpu):
            machine.events.append(("after", owner, callback, event))

        cpu.hook("le_control", set_instant)
        cpu.hook("le_at_event", at_event)
        cpu.hook("le_after_event", after_event)

    for completion, callback in ((2, pair.address("le_apply_update")),
                                 (5, pair.address("le_apply_channels"))):
        for instant in (0, 1, 0xFFFF):
            install(pair, link, ((completion << 8) | 255,))
            for cpu in pair.both:
                cpu.write(link + field("LeLink.instant"), "H", instant)
            pair.call("le_finish_procedure", link, PACKET, 0)
            for side, cpu in enumerate(pair.both):
                expected = [("control", cpu.at(slot), 4, instant),
                            ("at", link, callback[side], (instant-1) & 0xFFFFFFFF)]
                if completion == 2:
                    success = pair.address("le_update_success")
                    expected.append(("after", link, success[side], instant))
                require(cpu.events == expected, "LE instant snapshot")

    # Version and termination have no peer-rejection completion codes.
    # The queue entry must remain active when the assertion fires.
    class UnexpectedResult(Exception):
        pass

    def asserted(*_):
        raise UnexpectedResult

    for cpu in pair.both:
        cpu.hook("cpu_assert_debug", asserted)
    for completion in (8, 14):
        index = install(pair, link, ((completion << 8) | 255,))
        for result in (1, 2, 3):
            for cpu in pair.both:
                try:
                    cpu.call("le_finish_procedure",
                             link, PACKET, result)
                except UnexpectedResult:
                    require(cpu.read(link + field("LeLink.read"), "B") == (index,),
                            "Invalid completion advanced")
                    require(cpu.read(procedure(link, index), "I") == (ACTIONS,),
                            "Lost pending action")
                    continue
                raise AssertionError("Expected invalid procedure result assertion")
            pair.check("LE unexpected result")
    pair.call("le_close", link, budget=30000)
    return pair.results()


def test_faults(elf, app):
    """Exercise deferred LE callbacks with missing resources or a stale context."""
    counts, coverage = Counter(), set()

    def collect(pair):
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)

    # Use the complete event pool for one packet. A connection update
    # must stop before publishing anything or touching the live packet.
    pair, link = setup(elf, app)
    pool, capacity = EVENTS, size("le_event_memory")
    packet = pair.call("packet_alloc", pool, capacity-36-size("Packet"), result=True)
    require(packet == pool + size("PacketPool") + size("Packet"), "Reserve the full LE event pool")
    snapshot = pair.factory.load(pool, capacity)
    expect_le_assert(pair, "le_update_success", link)
    require(pair.factory.load(pool, capacity) == snapshot, "Event storage changed on exhaustion")
    collect(pair)

    # Both the 40 s response deadline and high-duty advertising timeout
    # must be armed before proceeding. Occupy the two static timer slots
    # and decline the fallback allocation.
    for response in (False, True):
        if response:
            pair, owner = setup(elf, app)
            name, handle = "le_start_response_timer", field("LeLink.response_timer")
        else:
            pair, owner = advertising_pair(elf, app), PAYLOAD+128
            name, handle = "le_adv_schedule", field("Advertiser.timer")
            for cpu in pair.both:
                cpu.write(at("advertising"), "I", PAYLOAD)
                cpu.write(PAYLOAD, "IIHHBBB6sBB", 0, owner, 32, 64, 1, 0, 0, PEER, 7, 0)
                cpu.write(owner, "I", SLOTS)
        for i in (1, 2):
            require(pair.call("timer_add", i, HANDLER, 100, result=True),
                    "Reserve static timer")
        snapshots = []
        for cpu in pair.both:
            def deny(length, *_, machine=cpu):
                machine.events.append(length)
                return 0

            cpu.hook("malloc", deny)
            cpu.write(owner+handle, "I", 0xFFFFFFFF)
            snapshots.append([cpu.load(addr, length) for addr, length in TIMER_RAM])
        expect_le_assert(pair, name, owner)
        for cpu, before in zip(pair.both, snapshots, strict=True):
            require(cpu.events == [size("Timer")] and cpu.read(owner+handle, "I") == (0,),
                    f"{name} retained a timer after allocation failed")
            require([cpu.load(addr, length) for addr, length in TIMER_RAM] == before,
                    f"{name} disturbed another timer")
        collect(pair)

    # Inject late callbacks at the radio boundary. Neither has an active
    # owner. No peer record or pending work should be published.
    pair = advertising_pair(elf, app)
    for cpu in pair.both:
        require(cpu.read(at("advertising"), "I") == (0,), "Unexpected advertising context")
        cpu.store(PAYLOAD, b"\xa5" * 24)
    expect_le_assert(pair, "le_directed_peer", PAYLOAD)
    require(pair.factory.load(PAYLOAD, 24) == b"\xa5" * 24, "Peer write without an owner")
    collect(pair)

    pair = link_pair(elf, app)

    def layer_state():
        return [pair.factory.load(*window) for window in variables("le_layer", "le_event_memory")]

    snapshot = layer_state()
    expect_le_assert(pair, "le_link_event", 0, 42)
    require(layer_state() == snapshot, "Stale event altered the link layer")
    collect(pair)
    return counts, coverage
