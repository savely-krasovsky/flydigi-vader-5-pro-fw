"""LE link callbacks across the ISR, controller worker and timer task."""

from diff_le import LePort, LAYER, PAYLOAD, RADIOS, SLOTS
from diff_le_adv import advertising_pair
from le_callbacks import APPLY_CHANNELS, CALLBACKS, FAILED
from machine import OK, RETURN, require


def link_pair(elf, app, model=LePort):
    pair = advertising_pair(elf, app, model)
    pair.failed = pair.address(FAILED, "le_connection_failed")
    pair.apply_channels = pair.address(APPLY_CHANNELS, "le_apply_channels")
    pair.windows += ((LAYER, 556), (0x4EAC, 4))
    for cpu in pair.both:
        cpu.write(LAYER+16, "I", 0x4D40)
        cpu.write(LAYER+36, "II", LAYER+36, LAYER+36)
    pair.call("packet_pool_init", 0x1E0ED9E, LAYER+44, 512, result=True)
    for cpu in pair.both:
        cpu.write(LAYER, "II", LAYER+44, LAYER+44)
    return pair


def new_link(pair):
    slot = pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
    link = pair.call("le_alloc_checked", 0x1E0E624, 304, result=True)
    for cpu in pair.both:
        cpu.write(link, "I", slot)
        cpu.write(link+52, "BB", 6, 1)
        cpu.write(link+112, "H", 0x50)
        cpu.write(link+28, "HHH5s", 30, 2, 400, b"\x81\x20\x20\x11\x0f")
        cpu.write(link+40, "H", 115)
        cpu.write(LAYER+32, "HB", 1, 1)
        for offset in (124, 220, 228, 236):
            cpu.write(link+offset, "II", link+offset, link+offset)
        cpu.write(RADIOS+338, "B", 7)
    pair.call("list_add_tail", 0x1E0E274, link+44, LAYER+36)
    pair.call("le_set_callbacks", 0x1E1A0BA, RADIOS, link,
              pair.address(CALLBACKS, "le_link_callbacks"))
    return link


def check_pending_close(pair):
    # Disconnect before any callbacks are due. All four queues contain
    # several allocations so a removal must retain the following entry.
    link = new_link(pair)
    for event in (37, 38, 39):
        pair.call("le_at_event", 0x1E1AC4C, link, pair.apply_channels, event)
        pair.call("le_after_event", 0x1E1AC70, link, pair.failed, event)
        for offset, values in ((220, pair.apply_channels), (124, (2, 2))):
            entry = pair.call("le_alloc_checked", 0x1E0E624, 12, result=True)
            for cpu, value in zip(pair.both, values):
                cpu.write(entry+8, "I", value)
            pair.call("le_add_tail", 0x1E0E632, entry, link+offset)
    for offset in (220, 228, 236, 124):
        head = link+offset
        first, last = pair.factory.read(head, "II")
        require(head != first != last and last != head, "Nonempty LE teardown queue")
        if offset in (228, 236):
            require(pair.factory.read(first+12, "I") == (37,) and
                    pair.factory.read(last+12, "I") == (39,), "Event queue order")
    pair.call("le_close", 0x1E1B26C, link, budget=50000)
    require(pair.factory.read(LAYER+36, "II") == (LAYER+36, LAYER+36), "Unlinked LE connection")
    require(pair.factory.read(LAYER+32, "HB") == (0, 0), "Freed LE connection handle")
    require(pair.factory.read(SLOTS, "I") == (0,), "Freed LE radio")


def check_event_snapshot(pair):
    link = new_link(pair)
    advance, boundary = 0x1DF8400, 0x1DF8480
    for cpu in pair.both:
        def update(owner, *_, machine=cpu):
            require(machine.read(owner+56, "H") == (0xffff,), "LE event counter at callback")
            machine.events.append(("advance", owner))
            machine.write(owner+56, "H", 0)

        cpu.hook(advance, update)
        cpu.hook(boundary, lambda owner, *_, m=cpu: m.events.append(("boundary", owner)))
        cpu.write(LAYER+29, "BB", 0, 5)

    # The first callback changes the counter from 0xffff to zero. A reload
    # would put the second action in the future and wake the worker early.
    pair.call("le_at_event", 0x1E1AC4C, link, advance, 0xffff)
    pair.call("le_at_event", 0x1E1AC4C, link, boundary, 0x7ffe)
    pair.call("le_after_event", 0x1E1AC70, link, pair.failed, 0)
    pair.call("le_link_event", 0x1E1AB96, link, 0xffff)
    for cpu in pair.both:
        require(cpu.events == [("advance", link), ("boundary", link)], "LE instant snapshot")
        require(cpu.read(link+56, "H") == (0,), "LE callback counter update")
        require(cpu.read(LAYER+29, "BB") == (0, 5), "Worker woken before deferred instant")
    pair.call("le_link_event", 0x1E1AB96, link, 0)
    require(pair.factory.read(LAYER+29, "BB") == (1, 0), "Worker slept through deferred instant")
    pair.call("le_close", 0x1E1B26C, link, budget=40000)


def check_deferred_boundary(pair):
    link = new_link(pair)
    for cpu in pair.both:
        cpu.write(LAYER+29, "BB", 0, 5)

    # A distance of 0x7ffe is still in the future. At 0x7fff the worker
    # must wake even if the first queued action is still pending. The
    # radio leaves both entries for the worker.
    head = link+236
    for distance, state in ((0x7ffe, (0, 5)), (0x7fff, (1, 0))):
        pair.call("le_after_event", 0x1E1AC70, link, pair.failed, distance)
        queue = pair.factory.read(head, "II")
        pair.call("le_link_event", 0x1E1AB96, link, 0)
        for cpu in pair.both:
            require(cpu.read(LAYER+29, "BB") == state, "Deferred LE action boundary")
            require(cpu.read(head, "II") == queue, "Radio consumed a worker action")
    pair.call("le_close", 0x1E1B26C, link, budget=40000)


def compare(elf, app):
    pair = link_pair(elf, app)
    # The radio and link layer share the heap. Reuse a dirty record across
    # the two entry points and check that the full payload gets cleared.
    for size in (20, 24, 120, 128, 304):
        record = pair.call("le_allocate", 0x1E0E602, size, result=True)
        for cpu in pair.both:
            cpu.store(record, b"\xa5" * size)
        pair.call("le_release", 0x1E0E8BE, record)
        reused = pair.call("le_alloc_checked", 0x1E0E624, size, result=True)
        require(reused == record, "LE heap reuse")
        for cpu in pair.both:
            require(cpu.load(reused, size) == bytes(size), "LE object initialization")
        pair.call("le_free", 0x1E0E8C2, reused)
    link = new_link(pair)
    for cpu in pair.both:
        callbacks = cpu.symbols.get("le_link_callbacks", CALLBACKS)
        require(cpu.read(RADIOS+476, "I") == (callbacks,), "LE slot callback table")
    pair.call("le_after_event", 0x1E1AC70, link, pair.failed, 6)
    pair.call("le_at_event", 0x1E1AC4C, link, pair.apply_channels, 4)
    for event in (65535, 0, 1, 2, 3, 4, 5):
        pair.call("le_link_event", 0x1E1AB96, link, event)
    require(pair.factory.read(link+228, "II") == (link+228, link+228), "Channel update dispatched")
    for cpu in pair.both:
        cpu.write(PAYLOAD+8, "HB", 0x10, 0)
        cpu.write(LAYER+29, "BB", 0, 5)
    pair.call("le_link_received", 0x1E1AAD2, link, PAYLOAD)
    require(pair.factory.read(link+52, "B") == (7,), "First packet establishes link")
    require(pair.factory.read(link+236, "II") == (link+236, link+236), "Deadline cancelled")
    require(pair.factory.read(RADIOS+332, "I") == (280,), "Narrow tracking window")
    require(pair.factory.read(LAYER+29, "BB") == (0, 5), "Empty continuation")
    for llid in range(4):
        for length in (0, 1, 27, 251):
            for cpu in pair.both:
                cpu.write(PAYLOAD+8, "HBxH", llid << 4, length, llid << 4)
                cpu.write(LAYER+29, "BB", 0, 5)
            pair.call("le_link_received", 0x1E1AAD2, link, PAYLOAD)
            pair.call("le_link_sent", 0x1E1AB6C, link, PAYLOAD)
    require(pair.factory.read(link+116, "II") == (8, 4), "Data and control acknowledgements")
    for i in range(12):
        pair.call("le_consume_sent", 0x1E0E908, link + (116 if i < 8 else 120))
    # Both pending counts are full words. Their updates wrap at the
    # boundary and must leave the adjacent counter alone.
    for offset in (116, 120):
        pair.call("le_consume_sent", 0x1E0E908, link+offset)
        expected = (0xFFFFFFFF, 0) if offset == 116 else (0, 0xFFFFFFFF)
        require(pair.factory.read(link+116, "II") == expected, "ACK underflow")
        pair.call("le_count_sent", 0x1E0E8C4, link+offset)
        require(pair.factory.read(link+116, "II") == (0, 0), "ACK rollover")
    for role in (0, 1):
        for cpu in pair.both:
            cpu.write(link+53, "B", role)
            cpu.write(link+108, "I", 3)
            cpu.write(link+25, "B", 2)
            cpu.write(RADIOS+338, "B", 6+role)
        pair.call("le_apply_update", 0x1E1A924, link)
        pair.call("le_link_received", 0x1E1AAD2, link, PAYLOAD)
        require(pair.factory.read(RADIOS+332, "I") == (280*role,), "Window after update")
    for instant in (0, 1, 32767, 32768, 65535):
        pair.call("le_after_event", 0x1E1AC70, link, pair.failed, instant)
        pair.call("le_at_event", 0x1E1AC4C, link, pair.apply_channels, instant)
        pair.call("le_link_event", 0x1E1AB96, link, 65534)
    for flags in (0, 1, 2, 3):
        for cpu in pair.both:
            cpu.write(link+108, "I", flags)
        pair.call("le_apply_update", 0x1E1A924, link)
        require(pair.factory.read(link+108, "I") == (flags & ~1,), "Pending update bit")
        require(pair.factory.read(link+220, "I") != (link+220,), "Missing window callback")
        pair.call("le_link_received", 0x1E1AAD2, link, PAYLOAD)
        require(pair.factory.read(link+220, "I") == (link+220,), "Window callback retained")
    pair.call("le_close", 0x1E1B26C, link, budget=40000)
    require(pair.factory.read(LAYER+32, "HB") == (0, 0), "Connection handle released")
    require(pair.factory.read(SLOTS, "I") == (0,), "Slot released")
    check_pending_close(pair)
    check_event_snapshot(pair)
    check_deferred_boundary(pair)
    # A request with the heap marker set fails before mapping any pages.
    # Follow the allocator into the real assertion handler and stop there.
    for cpu in pair.both:
        core = cpu.cpu
        cpu.tracing = True
        core.pc = cpu.symbols.get("le_alloc_checked", 0x1E0E624)
        core.set_reg("sp", cpu.call_stack)
        core.set_reg("rets", RETURN)
        core.set_reg(0, 0x5A5A0000)
        require(cpu.run(1024) == 1024 and core.status == OK, "LE allocation failure")
        handler = cpu.symbols.get("cpu_assert_debug", 0x1E003AC)
        require(handler in cpu.visited, "Missing controller assertion")
        spin = core.pc
        require(core.step() == 1 and core.pc == spin, "LE allocation halt")
    pair.check("LE allocation assertion")
    return pair.results()


def start_advertising(pair, policy):
    from diff_le_adv import command, PEER
    from struct import pack

    command(pair, 6, pack("<HHBBB6sBB", 32, 160, 0, 0, 0, PEER, 7, policy))
    command(pair, 10, b"\1")
    return pair.factory.read(RADIOS+472, "I")[0]


def connect_payload(address, local, accuracy):
    from struct import pack

    ll = pack("<4s3sBHHHH5sB", b"abcd", b"xyz", 1, 2, 40, 2, 100, b"\xff"*4+b"\x1f",
              accuracy << 5 | 5)
    return address+local+ll


def connect_request(cpu, packet, kind, address, accuracy):
    from diff_le_adv import LOCAL

    cpu.write(packet+8, "HB", 5 | kind << 7, 34)
    cpu.store(packet+25, connect_payload(address, LOCAL, accuracy))


def check_supervision(pair, link, state, reason):
    from context import JIFFIES
    from timers import NORMAL, TaskTimers, timers

    # CONNECT_IND requested 100 units of 10 ms. The timer must own this
    # link, and a late second expiry must not report the disconnect twice.
    for cpu in pair.both:
        timer, = timers(cpu, NORMAL)
        callback = cpu.symbols.get("le_supervision_expired", 0x1E1AC18)
        require(cpu.read(timer+8, "II") == (callback, link), "LE supervision callback")
        require(cpu.read(timer+24, "I") == (1000,), "LE supervision interval")
        ident, = cpu.read(timer+28, "H")
        require(ident and cpu.read(link+248, "I") == (ident,), "Active LE supervision timer")
        cpu.write(link+52, "B", state)
    if state == 7:
        # Change the timeout of an established connection across a tick
        # wrap. The timer owns the same link and stores milliseconds.
        now, timeout = 0xFFFFFFF0, 321
        for cpu in pair.both:
            cpu.write(JIFFIES, "I", now)
            cpu.write(link+32, "H", timeout)
        pair.call("le_apply_update", 0x1E1A924, link, budget=30000)
        for cpu in pair.both:
            active, = timers(cpu, NORMAL)
            require(active == timer and cpu.read(active+28, "H") == (ident,) and
                    cpu.read(active+12, "I") == (link,), "Update must retain the supervision timer")
            require(cpu.read(active+20, "II") == ((now + timeout) & 0xFFFFFFFF, timeout * 10),
                    "Updated LE supervision deadline and interval")
    pair.call("le_supervision_expired", 0x1E1AC18, 0)
    for cpu in pair.both:
        require(not cpu.events and cpu.read(link+52, "B") == (state,) and
                cpu.read(link+248, "I") == (ident,), "Ignore expiry without a link")
    handle, = pair.factory.read(link+112, "H")
    for expected in ([(4, bytes((5, 4, 0, handle, 0, reason)))], []):
        pair.call("le_supervision_expired", 0x1E1AC18, link, budget=20000)
        for cpu in pair.both:
            require(cpu.events == expected, "LE supervision disconnect")
            require(cpu.read(link+52, "B") == (8,), "Terminated LE link")
            timer, = timers(cpu, NORMAL)
            require(cpu.read(link+248, "I") == (0,) and cpu.read(timer+27, "B") == (1,),
                    "Cancelled LE supervision timer")
    for cpu in pair.both:
        require(TaskTimers.process(cpu) == 0 and not list(timers(cpu, NORMAL)),
                "Timer task reclaimed the cancelled timer")
    pair.check("LE supervision cleanup")


def compare_requests(elf, app):
    from diff_le_adv import command, LOCAL, PEER

    pair = link_pair(elf, app)
    pair.call("le_accept_init", 0x1E1BEFC)
    command(pair, 17, b"\1"+PEER)
    packet = PAYLOAD+96
    for policy in range(4):
        sender = start_advertising(pair, policy)
        for kind, address in ((0, PEER), (1, PEER), (1, PEER[::-1])):
            for cpu in pair.both:
                cpu.write(packet+8, "HB", 3 | (kind << 7), 12)
                cpu.store(packet+25, address+LOCAL)
            pair.call("le_adv_received", 0x1E1BDAA, sender, packet)
            matched = kind and address == PEER
            require(pair.factory.read(0xF1D8, "B") == (bool(policy & 1 and not matched),),
                    "Scan request policy")
            if policy & 2 and not matched:
                for cpu in pair.both:
                    connect_request(cpu, packet, kind, address, 1)
                pair.call("le_adv_received", 0x1E1BDAA, sender, packet, budget=80000)
                require(pair.factory.read(0xF1D8, "B") == (1,), "Connection rejected")
                require(pair.factory.read(RADIOS+472, "II") == (sender, 0x1E1A8F0), "Advertising resumed")
        command(pair, 10, b"\0")

    for index in range(16):
        accuracy = index & 7
        ppm = (500, 250, 150, 100, 75, 50, 30, 20)[accuracy]
        sender = start_advertising(pair, 3)
        for cpu in pair.both:
            connect_request(cpu, packet, 1, PEER, accuracy)
            cpu.write(LAYER+32, "HB", (1 << index)-1, 0)
            cpu.write(0x4E00, "HH", 251, 2120)
            cpu.write(0x4D5F, "B", 0x20)
            cpu.write(0x4E04, "B", 0x41)
        pair.call("le_adv_received", 0x1E1BDAA, sender, packet, budget=30000)
        link, callbacks = pair.factory.read(RADIOS+472, "II")
        require(link and callbacks == CALLBACKS, "Transition to connection callbacks")
        require(pair.factory.load(link, 304) == pair.rebuilt.load(link, 304), "Connection state")
        require(pair.factory.read(link+40, "H") == (2 * ((500+ppm)*40*3//800+1),),
                "SCA window widening")
        require(pair.factory.read(link+52, "BB") == (6, 1), "Peripheral awaiting first data")
        pair.call("le_peripheral_connected", 0x1E1BA66, link, packet, budget=30000)
        require(pair.factory.read(link+112, "H") == (0x50+index,), "Lowest available handle")
        require(pair.factory.read(LAYER+32, "HB") == ((2 << index)-1, 255), "Registration byte")
        require(pair.factory.read(link+284, "HH") == (27, 64), "Negotiated octets")
        require(pair.factory.read(link+296, "HH") == (328, 328), "Negotiated time")
        pair.call("le_length_changed", 0x1E1B530, link)
        for subevent, size in ((1, 19), (7, 11)):
            event = pair.call("packet_pop", 0x1E0E8DE, LAYER+44, result=True)
            require(event and pair.factory.read(event, "BBB") == (62, size, subevent), "LE event")
            pair.call("packet_release", 0x1E0E4FE, event)
        if index < 3:
            state, reason = ((6, 8), (7, 8), (0, 0x3E))[index]
            check_supervision(pair, link, state, reason)
        pair.call("le_close", 0x1E1B26C, link, budget=30000)
        require(pair.factory.read(LAYER+32, "HB") == ((1 << index)-1, 254), "Teardown byte")

    # All handles are occupied. The connection still owns the radio slot
    # when allocation halts, and the advertising context is already gone.
    class ControllerAssert(Exception):
        pass

    def asserted(*_):
        raise ControllerAssert

    sender = start_advertising(pair, 3)
    for cpu in pair.both:
        connect_request(cpu, packet, 1, PEER, 0)
        cpu.write(LAYER+32, "HB", 0xFFFF, 0)
    pair.call("le_adv_received", 0x1E1BDAA, sender, packet, budget=30000)
    link, = pair.factory.read(RADIOS+472, "I")
    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), asserted)
        try:
            cpu.call(cpu.symbols.get("le_peripheral_connected", 0x1E1BA66),
                     link, packet, budget=30000)
        except ControllerAssert:
            require(cpu.read(0x4DF8, "I") == (0,), "Retained advertiser on handle exhaustion")
            require(cpu.read(SLOTS, "I") == (RADIOS,), "Lost connection slot")
            require(cpu.read(LAYER+32, "H") == (0xFFFF,), "Reused an occupied handle")
            continue
        raise AssertionError("Missing handle exhaustion assertion")
    pair.check("LE handle exhaustion")
    # The RX callback ignores other advertising PDU types. The filter
    # itself asserts before clearing the previous decision.
    for kind in (0, 1, 2, 4, 6, 15):
        for cpu in pair.both:
            cpu.write(packet+8, "HB", kind | 0x10, 0)
            cpu.write(0xF1D8, "I", 0xA5A5A501)
        pair.call("le_adv_received", 0x1E1BDAA, 0, packet)
        for cpu in pair.both:
            try:
                cpu.call(cpu.symbols.get("le_filter_request", 0x1E1BB7A), packet)
            except ControllerAssert:
                require(cpu.read(0xF1D8, "I") == (0xA5A5A501,), "Filter cleared on invalid PDU")
                continue
            raise AssertionError("Missing LE request type assertion")
        pair.check("LE request type assertion")
    return pair.results()
