"""LE link callbacks across the ISR, controller worker and timer task."""

from struct import pack

from addresses import at, field, size
from context import JIFFIES
from le_callbacks import CALLBACKS
from machine import OK, RETURN, require
from test_diff_le import EVENTS, LAYER, PAYLOAD, RADIOS, SLOTS, LePort, le_radio, variables
from test_diff_le_adv import LOCAL, PEER, advertising_pair, command
from timers import NORMAL, TaskTimers, timers

WORKER_READY, HANDLES = at("le_layer", "worker.ready"), at("le_layer", "handles")
LINKS, REJECTED = at("le_layer", "links"), at("le_request_rejected")
# The queues of a link.
ON_RECEIVE, ON_EVENT = field("LeLink.on_receive"), field("LeLink.on_event")
AFTER_EVENT, OUTSTANDING = field("LeLink.after_event"), field("LeLink.outstanding")
QUEUES = ON_RECEIVE, ON_EVENT, AFTER_EVENT, OUTSTANDING
SENT_DATA, SENT_CONTROL = field("LeLink.sent_data"), field("LeLink.sent_control")


def link_pair(elf, app, model=LePort):
    pair = advertising_pair(elf, app, model)
    pair.failed = pair.address("le_connection_failed")
    pair.apply_channels = pair.address("le_apply_channels")
    pair.windows += variables("le_layer", "le_event_memory", "le_current_radio")
    for cpu in pair.both:
        cpu.write(at("le_layer", "worker.group"), "I", at("controller_workers"))
        cpu.write(LINKS, "II", LINKS, LINKS)
    pair.call("packet_pool_init", EVENTS, size("le_event_memory"), result=True)
    for cpu in pair.both:
        cpu.write(LAYER, "II", EVENTS, EVENTS)
    return pair


def new_link(pair):
    slot = pair.call("le_slot_open", result=True, budget=20000)
    link = pair.call("le_alloc_checked", size("LeLink"), result=True)
    for cpu in pair.both:
        cpu.write(link, "I", slot)
        cpu.write(link + field("LeLink.state"), "BB", 6, 1)
        cpu.write(link + field("LeLink.handle"), "H", 0x50)
        cpu.write(link + field("LeLink.parameters.interval"), "HHH5s", 30, 2, 400,
                  b"\x81\x20\x20\x11\x0f")
        cpu.write(link + field("LeLink.parameters.widening"), "H", 115)
        cpu.write(HANDLES, "HB", 1, 1)
        for queue in QUEUES:
            cpu.write(link+queue, "II", link+queue, link+queue)
        cpu.write(le_radio("state"), "B", 7)
    pair.call("list_link_tail", link + field("LeLink.entry"), LINKS)
    pair.call("le_set_callbacks", RADIOS, link,
              pair.address("le_link_callbacks"))
    return link


def check_pending_close(pair):
    # Disconnect before any callbacks are due. All four queues contain
    # several allocations so a removal must retain the following entry.
    link = new_link(pair)
    for event in (37, 38, 39):
        pair.call("le_at_event", link, pair.apply_channels, event)
        pair.call("le_after_event", link, pair.failed, event)
        for offset, values in ((ON_RECEIVE, pair.apply_channels), (OUTSTANDING, (2, 2))):
            entry = pair.call("le_alloc_checked", 12, result=True)
            for cpu, value in zip(pair.both, values):
                cpu.write(entry+8, "I", value)
            pair.call("le_add_tail", entry, link+offset)
    for offset in QUEUES:
        head = link+offset
        first, last = pair.factory.read(head, "II")
        require(head != first != last and last != head, "Nonempty LE teardown queue")
        if offset in (ON_EVENT, AFTER_EVENT):
            require(pair.factory.read(first+12, "I") == (37,) and
                    pair.factory.read(last+12, "I") == (39,), "Event queue order")
    pair.call("le_close", link, budget=50000)
    require(pair.factory.read(LINKS, "II") == (LINKS, LINKS), "Unlinked LE connection")
    require(pair.factory.read(HANDLES, "HB") == (0, 0), "Freed LE connection handle")
    require(pair.factory.read(SLOTS, "I") == (0,), "Freed LE radio")


def check_event_snapshot(pair):
    link = new_link(pair)
    advance, boundary = 0x1DF8400, 0x1DF8480
    for cpu in pair.both:
        def update(owner, *_, machine=cpu):
            require(machine.read(owner + field("LeLink.event_count"), "H") == (0xffff,),
                    "LE event counter at callback")
            machine.events.append(("advance", owner))
            machine.write(owner + field("LeLink.event_count"), "H", 0)

        cpu.hook(advance, update)
        cpu.hook(boundary, lambda owner, *_, m=cpu: m.events.append(("boundary", owner)))
        cpu.write(WORKER_READY, "BB", 0, 5)

    # The first callback changes the counter from 0xffff to zero. A reload
    # would put the second action in the future and wake the worker early.
    pair.call("le_at_event", link, advance, 0xffff)
    pair.call("le_at_event", link, boundary, 0x7ffe)
    pair.call("le_after_event", link, pair.failed, 0)
    pair.call("le_link_event", link, 0xffff)
    for cpu in pair.both:
        require(cpu.events == [("advance", link), ("boundary", link)], "LE instant snapshot")
        require(cpu.read(link + field("LeLink.event_count"), "H") == (0,),
                "LE callback counter update")
        require(cpu.read(WORKER_READY, "BB") == (0, 5), "Worker woken before deferred instant")
    pair.call("le_link_event", link, 0)
    require(pair.factory.read(WORKER_READY, "BB") == (1, 0),
            "Worker slept through deferred instant")
    pair.call("le_close", link, budget=40000)


def check_deferred_boundary(pair):
    link = new_link(pair)
    for cpu in pair.both:
        cpu.write(WORKER_READY, "BB", 0, 5)

    # A distance of 0x7ffe is still in the future. At 0x7fff the worker
    # must wake even if the first queued action is still pending. The
    # radio leaves both entries for the worker.
    head = link+AFTER_EVENT
    for distance, state in ((0x7ffe, (0, 5)), (0x7fff, (1, 0))):
        pair.call("le_after_event", link, pair.failed, distance)
        queue = pair.factory.read(head, "II")
        pair.call("le_link_event", link, 0)
        for cpu in pair.both:
            require(cpu.read(WORKER_READY, "BB") == state, "Deferred LE action boundary")
            require(cpu.read(head, "II") == queue, "Radio consumed a worker action")
    pair.call("le_close", link, budget=40000)


def test_le_link(elf, app):
    pair = link_pair(elf, app)
    # The radio and link layer share the heap. Reuse a dirty record across
    # the two entry points and check that the full payload gets cleared.
    for length in (20, 24, 120, 128, size("LeLink")):
        record = pair.call("le_allocate", length, result=True)
        for cpu in pair.both:
            cpu.store(record, b"\xa5" * length)
        pair.call("le_release", record)
        reused = pair.call("le_alloc_checked", length, result=True)
        require(reused == record, "LE heap reuse")
        for cpu in pair.both:
            require(cpu.load(reused, length) == bytes(length), "LE object initialization")
        pair.call("le_free", reused)
    link = new_link(pair)
    for cpu in pair.both:
        require(cpu.read(le_radio("callbacks"), "I") == (cpu.at(CALLBACKS),),
                "LE slot callback table")
    pair.call("le_after_event", link, pair.failed, 6)
    pair.call("le_at_event", link, pair.apply_channels, 4)
    for event in (65535, 0, 1, 2, 3, 4, 5):
        pair.call("le_link_event", link, event)
    require(pair.factory.read(link+ON_EVENT, "II") == (link+ON_EVENT, link+ON_EVENT),
            "Channel update dispatched")
    for cpu in pair.both:
        cpu.write(PAYLOAD + field("LeReceive.header"), "HB", 0x10, 0)
        cpu.write(WORKER_READY, "BB", 0, 5)
    pair.call("le_link_received", link, PAYLOAD)
    require(pair.factory.read(link + field("LeLink.state"), "B") == (7,),
            "First packet establishes link")
    require(pair.factory.read(link+AFTER_EVENT, "II") == (link+AFTER_EVENT, link+AFTER_EVENT),
            "Deadline cancelled")
    require(pair.factory.read(le_radio("window"), "I") == (280,), "Narrow tracking window")
    require(pair.factory.read(WORKER_READY, "BB") == (0, 5), "Empty continuation")
    for llid in range(4):
        for length in (0, 1, 27, 251):
            for cpu in pair.both:
                cpu.write(PAYLOAD + field("LeReceive.header"), "HBxH", llid << 4, length, llid << 4)
                cpu.write(WORKER_READY, "BB", 0, 5)
            pair.call("le_link_received", link, PAYLOAD)
            pair.call("le_link_sent", link, PAYLOAD)
    require(pair.factory.read(link+SENT_DATA, "II") == (8, 4), "Data and control acknowledgements")
    for i in range(12):
        pair.call("le_consume_sent", link + (SENT_DATA if i < 8 else SENT_CONTROL))
    # Both pending counts are full words. Their updates wrap at the
    # boundary and must leave the adjacent counter alone.
    for offset in (SENT_DATA, SENT_CONTROL):
        pair.call("le_consume_sent", link+offset)
        expected = (0xFFFFFFFF, 0) if offset == SENT_DATA else (0, 0xFFFFFFFF)
        require(pair.factory.read(link+SENT_DATA, "II") == expected, "ACK underflow")
        pair.call("le_count_sent", link+offset)
        require(pair.factory.read(link+SENT_DATA, "II") == (0, 0), "ACK rollover")
    for role in (0, 1):
        for cpu in pair.both:
            cpu.write(link + field("LeLink.role"), "B", role)
            cpu.write(link + field("LeLink.pending"), "I", 3)
            cpu.write(link + field("LeLink.parameters.window"), "B", 2)
            cpu.write(le_radio("state"), "B", 6+role)
        pair.call("le_apply_update", link)
        pair.call("le_link_received", link, PAYLOAD)
        require(pair.factory.read(le_radio("window"), "I") == (280*role,), "Window after update")
    for instant in (0, 1, 32767, 32768, 65535):
        pair.call("le_after_event", link, pair.failed, instant)
        pair.call("le_at_event", link, pair.apply_channels, instant)
        pair.call("le_link_event", link, 65534)
    for flags in (0, 1, 2, 3):
        for cpu in pair.both:
            cpu.write(link + field("LeLink.pending"), "I", flags)
        pair.call("le_apply_update", link)
        require(pair.factory.read(link + field("LeLink.pending"), "I") == (flags & ~1,),
                "Pending update bit")
        require(pair.factory.read(link+ON_RECEIVE, "I") != (link+ON_RECEIVE,),
                "Missing window callback")
        pair.call("le_link_received", link, PAYLOAD)
        require(pair.factory.read(link+ON_RECEIVE, "I") == (link+ON_RECEIVE,),
                "Window callback retained")
    pair.call("le_close", link, budget=40000)
    require(pair.factory.read(HANDLES, "HB") == (0, 0), "Connection handle released")
    require(pair.factory.read(SLOTS, "I") == (0,), "Slot released")
    check_pending_close(pair)
    check_event_snapshot(pair)
    check_deferred_boundary(pair)
    # A request with the heap marker set fails before mapping any pages.
    # Follow the allocator into the real assertion handler and stop there.
    for cpu in pair.both:
        core = cpu.cpu
        cpu.tracing = True
        core.pc = cpu.at("le_alloc_checked")
        core.set_reg("sp", cpu.call_stack)
        core.set_reg("rets", RETURN)
        core.set_reg(0, 0x5A5A0000)
        require(cpu.run(1024) == 1024 and core.status == OK, "LE allocation failure")
        require(cpu.at("cpu_assert_debug") in cpu.visited, "Missing controller assertion")
        spin = core.pc
        require(core.step() == 1 and core.pc == spin, "LE allocation halt")
    pair.check("LE allocation assertion")
    return pair.results()


def start_advertising(pair, policy):
    command(pair, 6, pack("<HHBBB6sBB", 32, 160, 0, 0, 0, PEER, 7, policy))
    command(pair, 10, b"\1")
    return pair.factory.read(le_radio("context"), "I")[0]


def connect_payload(address, local, accuracy):
    ll = pack("<4s3sBHHHH5sB", b"abcd", b"xyz", 1, 2, 40, 2, 100, b"\xff"*4+b"\x1f",
              accuracy << 5 | 5)
    return address+local+ll


def connect_request(cpu, packet, kind, address, accuracy):
    cpu.write(packet + field("LeReceive.header"), "HB", 5 | kind << 7, 34)
    cpu.store(packet + field("LeReceive.payload"), connect_payload(address, LOCAL, accuracy))


def check_supervision(pair, link, state, reason):
    # CONNECT_IND requested 100 units of 10 ms. The timer must own this
    # link, and a late second expiry must not report the disconnect twice.
    initial = {}
    for cpu in pair.both:
        timer, = timers(cpu, NORMAL)
        initial[cpu] = timer
        require(cpu.read(timer + field("Timer.callback"), "II") ==
                (cpu.at("le_supervision_expired"), link), "LE supervision callback")
        require(cpu.read(timer + field("Timer.interval"), "I") == (1000,),
                "LE supervision interval")
        ident, = cpu.read(timer + field("Timer.id"), "H")
        require(ident and cpu.read(link + field("LeLink.supervision_timer"), "I") == (ident,),
                "Active LE supervision timer")
        cpu.write(link + field("LeLink.state"), "B", state)
    if state == 7:
        # Change the timeout of an established connection across a tick
        # wrap. The timer owns the same link and stores milliseconds.
        now, timeout = 0xFFFFFFF0, 321
        for cpu in pair.both:
            cpu.write(JIFFIES, "I", now)
            cpu.write(link + field("LeLink.parameters.timeout"), "H", timeout)
        pair.call("le_apply_update", link, budget=30000)
        for cpu in pair.both:
            active, = timers(cpu, NORMAL)
            require(active == initial[cpu] and
                    cpu.read(active + field("Timer.id"), "H") == (ident,) and
                    cpu.read(active + field("Timer.argument"), "I") == (link,),
                    "Update must retain the supervision timer")
            require(cpu.read(active + field("Timer.deadline"), "II") ==
                    ((now + timeout) & 0xFFFFFFFF, timeout * 10),
                    "Updated LE supervision deadline and interval")
    pair.call("le_supervision_expired", 0)
    for cpu in pair.both:
        require(not cpu.events and cpu.read(link + field("LeLink.state"), "B") == (state,) and
                cpu.read(link + field("LeLink.supervision_timer"), "I") == (ident,),
                "Ignore expiry without a link")
    handle, = pair.factory.read(link + field("LeLink.handle"), "H")
    for expected in ([(4, bytes((5, 4, 0, handle, 0, reason)))], []):
        pair.call("le_supervision_expired", link, budget=20000)
        for cpu in pair.both:
            require(cpu.events == expected, "LE supervision disconnect")
            require(cpu.read(link + field("LeLink.state"), "B") == (8,), "Terminated LE link")
            timer, = timers(cpu, NORMAL)
            require(cpu.read(link + field("LeLink.supervision_timer"), "I") == (0,) and
                    cpu.read(timer + field("Timer.cancelled") + 3, "B") == (1,),
                    "Cancelled LE supervision timer")
    for cpu in pair.both:
        require(TaskTimers.process(cpu) == 0 and not list(timers(cpu, NORMAL)),
                "Timer task reclaimed the cancelled timer")
    pair.check("LE supervision cleanup")


def test_requests(elf, app):
    pair = link_pair(elf, app)
    pair.call("le_accept_init")
    command(pair, 17, b"\1"+PEER)
    packet = PAYLOAD+96
    for policy in range(4):
        sender = start_advertising(pair, policy)
        for kind, address in ((0, PEER), (1, PEER), (1, PEER[::-1])):
            for cpu in pair.both:
                cpu.write(packet + field("LeReceive.header"), "HB", 3 | (kind << 7), 12)
                cpu.store(packet + field("LeReceive.payload"), address+LOCAL)
            pair.call("le_adv_received", sender, packet)
            matched = kind and address == PEER
            require(pair.factory.read(REJECTED, "B") == (bool(policy & 1 and not matched),),
                    "Scan request policy")
            if policy & 2 and not matched:
                for cpu in pair.both:
                    connect_request(cpu, packet, kind, address, 1)
                pair.call("le_adv_received", sender, packet, budget=80000)
                require(pair.factory.read(REJECTED, "B") == (1,), "Connection rejected")
                require(pair.factory.read(le_radio("context"), "II") ==
                        (sender, at("advertiser_callbacks")), "Advertising resumed")
        command(pair, 10, b"\0")

    for index in range(16):
        accuracy = index & 7
        ppm = (500, 250, 150, 100, 75, 50, 30, 20)[accuracy]
        sender = start_advertising(pair, 3)
        for cpu in pair.both:
            connect_request(cpu, packet, 1, PEER, accuracy)
            cpu.write(HANDLES, "HB", (1 << index)-1, 0)
            cpu.write(at("le_initial_tx_octets"), "HH", 251, 2120)
            cpu.write(at("hci_info", "event_mask[7]"), "B", 0x20)
            cpu.write(at("le_info"), "B", 0x41)
        pair.call("le_adv_received", sender, packet, budget=30000)
        link = pair.read_pointer(le_radio("context"))
        for cpu in pair.both:
            require(link and cpu.read(le_radio("callbacks"), "I") == (cpu.at(CALLBACKS),),
                    "Transition to connection callbacks")
            require(cpu.read(link, "I") == (cpu.at(SLOTS),), "Connection slot")
        require(pair.factory.load(link + 4, size("LeLink") - 4) ==
                pair.rebuilt.load(link + 4, size("LeLink") - 4), "Connection state")
        require(pair.factory.read(link + field("LeLink.parameters.widening"), "H") ==
                (2 * ((500+ppm)*40*3//800+1),),
                "SCA window widening")
        require(pair.factory.read(link + field("LeLink.state"), "BB") == (6, 1),
                "Peripheral awaiting first data")
        pair.call("le_peripheral_connected", link, packet, budget=30000)
        require(pair.factory.read(link + field("LeLink.handle"), "H") == (0x50+index,),
                "Lowest available handle")
        require(pair.factory.read(HANDLES, "HB") == ((2 << index)-1, 255), "Registration byte")
        require(pair.factory.read(link + field("LeLink.length.tx"), "HH") == (27, 64),
                "Negotiated octets")
        require(pair.factory.read(link + field("LeLink.length.tx_time"), "HH") == (328, 328),
                "Negotiated time")
        pair.call("le_length_changed", link)
        for subevent, length in ((1, 19), (7, 11)):
            event = pair.call("packet_pop", EVENTS, result=True)
            require(event and pair.factory.read(event, "BBB") == (62, length, subevent), "LE event")
            pair.call("packet_release", event)
        if index < 3:
            state, reason = ((6, 8), (7, 8), (0, 0x3E))[index]
            check_supervision(pair, link, state, reason)
        pair.call("le_close", link, budget=30000)
        require(pair.factory.read(HANDLES, "HB") == ((1 << index)-1, 254), "Teardown byte")

    # All handles are occupied. The connection still owns the radio slot
    # when allocation halts, and the advertising context is already gone.
    class ControllerAssert(Exception):
        pass

    def asserted(*_):
        raise ControllerAssert

    sender = start_advertising(pair, 3)
    for cpu in pair.both:
        connect_request(cpu, packet, 1, PEER, 0)
        cpu.write(HANDLES, "HB", 0xFFFF, 0)
    pair.call("le_adv_received", sender, packet, budget=30000)
    link = pair.read_pointer(le_radio("context"))
    for cpu in pair.both:
        cpu.hook("cpu_assert_debug", asserted)
        try:
            cpu.call("le_peripheral_connected",
                     link, packet, budget=30000)
        except ControllerAssert:
            require(cpu.read(at("advertising"), "I") == (0,),
                    "Retained advertiser on handle exhaustion")
            require(cpu.read(SLOTS, "I") == (cpu.at(RADIOS),), "Lost connection slot")
            require(cpu.read(HANDLES, "H") == (0xFFFF,), "Reused an occupied handle")
            continue
        raise AssertionError("Missing handle exhaustion assertion")
    pair.check("LE handle exhaustion")
    # The RX callback ignores other advertising PDU types. The filter
    # itself asserts before clearing the previous decision.
    for kind in (0, 1, 2, 4, 6, 15):
        for cpu in pair.both:
            cpu.write(packet + field("LeReceive.header"), "HB", kind | 0x10, 0)
            cpu.write(REJECTED, "B", 1)
        pair.call("le_adv_received", 0, packet)
        for cpu in pair.both:
            try:
                cpu.call("le_filter_request", packet)
            except ControllerAssert:
                require(cpu.read(REJECTED, "B") == (1,), "Filter cleared on invalid PDU")
                continue
            raise AssertionError("Missing LE request type assertion")
        pair.check("LE request type assertion")
    return pair.results()
