"""Synchronous packet mapping, DMA banks and slot timer handoff."""

from itertools import product

from addresses import at, field, size
from machine import require
from test_diff_activity import CURRENT, HEAD, TIMER, define
from test_diff_classic_clock import CLOCK, SLOTS, STATE, fire
from test_diff_classic_start import VOICE
from test_diff_discovery import DATA, DiscoveryPort
from test_diff_exchange import BASE, EXCHANGE, radio_frame
from test_diff_radio_rx import expect_radio_assert
from test_diff_sniff import FIRST, LINKS, SECOND, radio_link, setup


def test_voice(elf, app):
    pair = setup(elf, app)
    for type_id in range(256):
        pair.call("radio_voice_type", type_id, result=True)
    for i in (0, 1, 2):
        pair.call("radio_voice_disable", i)
    for mask in (0, 1, 2, 3, 7):
        pair.call("radio_voice_slots", mask)
    for interval, timing, offset in product((2, 4, 6, 12, 24), (0, 2), range(2)):
        for cpu in pair.both:
            cpu.write(radio_link("esco"), "I", DATA)
            cpu.write(DATA+54, "BBB", timing, offset, interval)
            cpu.write(radio_frame("clock_offset_low"), "I", 11)
        for now in (0, 1, 2, 5, 6, 14, 1000, 0x3ffffff, 0x7ffffff):
            for cpu in pair.both:
                cpu.regs[CLOCK] = now
            pair.call("radio_voice_delay", LINKS, result=True)
    trim_shared_queues(pair)
    return pair.results()


def trim_shared_queues(pair):
    # Each synchronous radio link has its own queue. The controller
    # counts packets and consumes its drop budget across both links.
    # Each record is an EscoLink followed by an EscoConnection.
    stride = size("EscoLink") + size("EscoConnection")
    voices = DATA, DATA + stride
    heads = [voice + field("EscoLink.receive") for voice in voices]
    for i, connection in enumerate((FIRST, SECOND)):
        voice = voices[i]
        owned = voice + size("EscoLink")
        for cpu in pair.both:
            cpu.store(voice, bytes(stride))
            cpu.write(connection + field("LmpConnection.esco"), "I", owned)
            cpu.write(owned + field("EscoConnection.owner"), "I", connection)
            cpu.write(LINKS+320*i+256, "I", voice)
            cpu.write(heads[i], "II", heads[i], heads[i])

    def queue(i):
        packet = pair.call("receive_alloc", i, 32, result=True)
        require(packet, "Synchronous RX packet")
        pair.call("receive_enqueue", heads[i], packet)
        return packet

    def trim(first, second):
        pair.call("radio_voice_trim", budget=50000)
        for head, remaining in zip(heads, (first, second)):
            entries = (head, *remaining)
            for pos, entry in enumerate(entries):
                expected = entries[(pos+1) % len(entries)], entries[pos-1]
                require(pair.factory.read(entry, "II") == expected, "Shared voice drop budget")

    queue(0)
    next_pair = queue(1), queue(1)
    trim((), next_pair)
    trim((), ())
    queue(0)
    queue(0)
    retained, other = queue(0), queue(1)
    trim((retained,), (other,))
    trim((), (other,))
    trim((), ())


def check_voice_timer(pair, voice, callback, link=LINKS):
    for cpu in pair.both:
        index, = cpu.read(voice, "B")
        require(index < 8, "Voice timer allocated")
        context, handler = cpu.read(at("baseband", f"timers[{index}]"), "II")
        require(context == link and handler == cpu.symbols[callback],
                "The ACL link is the timer context for " + callback)


def open_voice(pair, link_type, transmit, receive, *, bases=(EXCHANGE,)*4, lengths=(32, 60),
               link=LINKS):
    tx_length, rx_length = lengths
    for cpu in pair.both:
        cpu.regs[CLOCK] = 100
        cpu.reads[BASE] = list(bases)
        if link == LINKS:
            cpu.write(radio_frame("mode"), "BB", 3, 0)
            cpu.write(radio_frame("clock_offset_low"), "I", 4)
        cpu.write(DATA, "10BHH", 9, 0x72, 2, 4, 12, 2, transmit, receive, 2, 0, tx_length,
                  rx_length)
    pair.call("radio_voice_open", link, DATA, link_type, budget=50000)
    voice = pair.read_pointer(link + field("RadioLink.esco"))
    require(voice and not pair.factory.reads[BASE], "Synchronous link and DMA base sampling")
    require(pair.factory.read(voice + field("EscoLink.type"), "B") == (link_type & 255,),
            "Stored link type")
    check_voice_timer(pair, voice, "radio_voice_anchor", link)
    interval = (0x30 if receive > 13 else 0) | (2 if link_type else 11)
    require(pair.factory.regs[VOICE+20] == interval, "Synchronous packet and address mode")
    # Packet lengths follow the peer's direction on the wire. Only the RX
    # packet selects the enhanced rate for both slots of the physical link.
    if link_type:
        packet = {7: 7, 12: 12, 13: 13, 38: 6, 44: 12, 55: 7, 61: 13}
    else:
        packet = {0: 5, 1: 6, 2: 7}
    expected = tx_length << 22 | rx_length << 12 | packet[transmit] << 8 | packet[receive] << 4
    require(pair.factory.regs[VOICE+24] == expected, "Voice packet types and lengths")
    rx, tx = pair.factory.read(voice + field("EscoLink.rx"),
                               "II"), pair.factory.read(voice + field("EscoLink.tx[0]"), "II")
    for i in (0, 1):
        require(pair.factory.load(tx[i] + field("TransmitPacket.data"), rx_length) ==
                b"\xaa"*rx_length,
                "Initial voice sample")
        require(pair.factory.regs[VOICE+12] >> (16*i) & 65535 ==
                tx[i] + field("TransmitPacket.data")-bases[3-i], "TX address")
        require(pair.factory.regs[VOICE+16] >> (16*i) & 65535 ==
                rx[i] + field("ReceivePacket.data")-bases[1-i], "RX address")
    return voice


def test_links(elf, app):
    pair = setup(elf, app)
    pair.call("radio_voice_close", LINKS)
    pair.call("slot_timer_allocate", result=True)
    for link_type, tx, rx, lengths in ((0, 0, 2, (32, 60)), (0, 1, 1, (32, 60)),
                                       (2, 7, 12, (32, 60)), (2, 38, 61, (32, 60)),
                                       (2, 44, 55, (32, 60)), (2, 38, 13, (60, 30)),
                                       (2, 13, 38, (30, 60))):
        voice = open_voice(pair, link_type, tx, rx, lengths=lengths)
        require(pair.factory.read(at("baseband", "timers_used"), "B") == (7,), "Two voice timers")
        require(pair.factory.regs[SLOTS+8] == 102, "Initial delay")
        fire(pair, 102, 2)
        check_voice_timer(pair, voice, "radio_voice_tick")
        require(pair.factory.read(voice + field("EscoLink.slot_request_age"), "B") == (20,),
                "First voice anchor")
        extra = pair.call("bt_malloc", 20, result=True)
        pending = pair.call("transmit_alloc", 30, result=True)
        for cpu in pair.both:
            cpu.write(voice + field("EscoLink.sync"), "I", extra)
            cpu.write(voice + field("EscoLink.tx[2]"), "I", pending)
        packet = pair.call("receive_alloc", 0, 30, result=True)
        pair.call("receive_enqueue", voice + field("EscoLink.receive"), packet)
        packet = pair.call("transmit_alloc", 30, result=True)
        pair.call("list_link_tail", packet + field("TransmitPacket.queue"),
                  voice + field("EscoLink.transmit"))
        pair.call("radio_voice_close", LINKS, budget=50000)
        require(pair.factory.read(at("baseband", "timers_used"), "B") == (1,),
                "Voice timers released")
        require(pair.factory.read(radio_link("esco"), "I") == (0,), "Synchronous link released")
    # Model a change of owner while slot_timer_release runs with IRQs
    # enabled. The old link is back by the time DMA cleanup starts.
    # The type field is a byte, but packet selection tests the full argument.
    voice = open_voice(pair, 0x100, 38, 61, bases=tuple(EXCHANGE+i*4 for i in range(4)))
    replacement = DATA+96

    def watch(cpu):
        released = []
        cpu.store(replacement, cpu.load(voice, size("EscoLink")))
        cpu.write(replacement, "BB", 7, 6)

        def release(index, *_):
            released.append(index)
            cpu.write(radio_link("esco"), "I", replacement if len(released) == 1 else voice)

        cpu.hook(cpu.symbols["slot_timer_release"], release)
        return released

    trace = [watch(cpu) for cpu in pair.both]
    pair.call("radio_voice_close", LINKS, budget=50000)
    require(trace == [[1, 6], [1, 6]], "Voice timer owner after first release")
    require(pair.factory.read(replacement, "BB") == (0, 6), "Timer cleared on current owner")
    counts, reached = pair.results()

    # Less than one EscoLink remains in the controller's 3 KiB pool.
    pair = setup(elf, app, DiscoveryPort)
    for cpu in pair.both:
        cpu.write(DATA, "10BHH", 9, 0x72, 2, 4, 12, 2, 7, 12, 2, 0, 32, 60)
    require(pair.call("bt_malloc", 2960, result=True), "Reserve the TX pool")
    expect_radio_assert(pair, "radio_voice_open", at("radio_voice_open"), LINKS, DATA, 2)
    require(pair.factory.read(radio_link("esco"), "I") == (0,), "No partial voice link published")
    calls, covered = pair.results()
    return counts + calls, reached | covered


def test_packets(elf, app):

    pair = setup(elf, app)
    pair.windows += ((at("msbc_sequence"), 1), (at("previous_voice_bank"), 1))
    for cpu in pair.both:
        require(cpu.read(at("msbc_sequence"), "B") == (0,), "Initial mSBC sequence")
        require(cpu.read(at("previous_voice_bank"), "B") == (0x55,), "No previous bank")
    pair.call("slot_timer_allocate", result=True)
    voice = open_voice(pair, 2, 7, 12)
    fire(pair, 102, 2)
    for cpu in pair.both:
        cpu.write(at("connections", "[0].esco"), "I", DATA)
        cpu.write(voice + field("EscoLink.discard"), "B", 0)
    for length in (30, 60):
        remaining = pair.call("radio_voice_space", 0, length, result=True)
        require(remaining == pair.call("receive_available", 0, length, result=True),
                "Synchronous payload capacity")
    for n, (last, bank, timing, sco, air) in enumerate(product(
            (0, 1, 0x55), (0, 1), (0, 4096), (0, 8), (2, 3))):
        length = 30 if air == 3 and n & 2 else 60
        if n % 8 == 0:
            queued = pair.call("transmit_alloc", 60, result=True)
            pair.call("list_link_tail", queued + field("TransmitPacket.queue"),
                      voice + field("EscoLink.transmit"))
        for cpu in pair.both:
            cpu.regs[CLOCK] = 100+n
            cpu.regs[VOICE] = 0x10000+bank
            cpu.regs[VOICE+4], cpu.regs[VOICE+20] = timing, sco
            cpu.regs[VOICE+24] = length << 22
            cpu.write(voice + field("EscoLink.parameters.air_mode"), "B", air)
            cpu.write(voice + field("EscoLink.parameters.tx_length"), "HH", length, length)
            cpu.write(voice + field("EscoLink.rx_count"), "B", 0)
            cpu.write(at("previous_voice_bank"), "B", last)
        packet = pair.read_pointer(voice + field("EscoLink.rx[0]")+4*bank)
        if n == 0:
            fire(pair, pair.factory.regs[SLOTS+8], 2)
        else:
            pair.call("radio_voice_tick", LINKS, budget=50000)
        valid = int(last != bank and (not timing or sco != 0))
        require(pair.factory.read(voice + field("EscoLink.rx_count"), "B") == (valid,),
                "Synchronous receive count")
        require(pair.factory.load(packet + field("ReceivePacket.hci"), 4) ==
                bytes([0, 0, 0 if valid else 32, length]),
                "Synchronous packet header")
        if n % 8 == 0:
            require(pair.factory.read(voice + field("EscoLink.tx[0]")+4*bank, "I") == (queued,),
                    "Rotate queued packet")
        pair.call("radio_voice_retry", LINKS, budget=50000)
        pair.call("radio_voice_retry", LINKS, budget=50000)
        if n % 2:
            pair.call("radio_voice_trim", budget=50000)
    tick_handoff(pair, voice)
    pair.call("radio_voice_close", LINKS, budget=50000)
    counts, reached = pair.results()
    for quota in (2, 1):
        calls, covered = voice_pressure(elf, app, quota)
        counts += calls
        reached.update(covered)
    return counts, reached


def voice_pressure(elf, app, quota):
    pair = setup(elf, app, DiscoveryPort)
    pair.call("slot_timer_allocate", result=True)
    voice = open_voice(pair, 2, 7, 12)
    fire(pair, 102, 2)
    for cpu in pair.both:
        cpu.regs[VOICE] = 0x10000
        cpu.regs[VOICE+24] = 60 << 22
        cpu.write(voice + field("EscoLink.retry_state"), "B", 0)
        cpu.write(voice + field("EscoLink.parameters.interval"), "BB", 6, 4)
    # No other link can take the six-slot interval. Rearm at the
    # end of the four-slot retransmission window.
    pair.call("radio_voice_retry", LINKS, budget=50000)
    require(pair.factory.read(voice + field("EscoLink.retry_state"), "B") == (1,) and
            pair.factory.regs[SLOTS+12] == 106,
            "Voice retry window")

    # The two initial DMA packets use 184 bytes. Both quotas force a
    # trim. Only the 2% limit allows another bank to be allocated.
    pair.call("receive_limit", 0, quota)
    first, second = pair.factory.read(voice + field("EscoLink.rx"), "II")
    if quota == 1:
        expect_radio_assert(pair, "radio_voice_tick", at("radio_voice_tick"), LINKS)
    else:
        pair.call("radio_voice_tick", LINKS, budget=50000)
    current, other = pair.factory.read(voice + field("EscoLink.rx"), "II")
    require(current != first and bool(current) == (quota == 2) and other == second,
            "Rotate only the completed RX bank")
    require(pair.factory.read(voice + field("EscoLink.pending_yields"), "B") == (1,),
            "Record yield even on allocation failure")
    return pair.results()


def tick_handoff(pair, voice):
    # The owner at entry retains its timer and both DMA banks. A new
    # owner arrives while reading the clock for the next anchor.
    active = pair.call("bt_malloc", size("EscoLink"), result=True)
    timer = pair.call("slot_timer_allocate", result=True)
    require(active and timer < 8, "Concurrent eSCO timer")
    packet = pair.read_pointer(voice + field("EscoLink.rx[0]"))
    retry, = pair.factory.read(voice + field("EscoLink.retry_timer"), "B")
    for cpu in pair.both:
        cpu.regs[CLOCK] = 100
        cpu.regs[VOICE] = 0x10000
        cpu.regs[VOICE+24] = 60 << 22
        cpu.write(voice + field("EscoLink.slot"), "B", 2)
        cpu.write(voice + field("EscoLink.parameters.tx_length"), "HH", 60, 60)
        cpu.store(active, cpu.load(voice, size("EscoLink")))
        cpu.write(active, "B", timer)
        for queue in (active + field("EscoLink.transmit"), active + field("EscoLink.receive")):
            cpu.write(queue, "II", queue, queue)

    def handoff(cpu):
        samples = 0

        def change(address, width, write, value):
            nonlocal samples
            if address == CLOCK and not write:
                samples += 1
                if samples == 1:
                    cpu.write(radio_link("esco"), "I", active)
                elif samples == 2:
                    # The slot count has already been sampled for this retry.
                    cpu.write(voice + field("EscoLink.slot"), "B", 1)
            return cpu.mmio(address, width, write, value)

        return change

    for cpu in pair.both:
        cpu.cpu.set_mmio(handoff(cpu))
    pair.call("radio_voice_tick", LINKS, budget=50000)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(radio_link("esco"), "I") == (cpu.at(active),),
                "Owner changed during clock read")
        require(cpu.read(voice + field("EscoLink.rx[0]"), "I") != (cpu.at(packet),) and
                cpu.read(active + field("EscoLink.rx[0]"), "I") == (cpu.at(packet),),
                "Rotate the original receive bank")
        require(cpu.regs[SLOTS+4+timer*4] == 0, "Leave the new owner's timer alone")
        require(cpu.regs[SLOTS+4+retry*4] == 104, "Use slot count from before timer setup")
        cpu.write(radio_link("esco"), "I", voice)
    pair.call("slot_timer_release", timer)
    pair.call("bt_free", active)


def test_schedule(elf, app):

    pair = setup(elf, app)
    pair.call("slot_timer_allocate", result=True)
    voice = open_voice(pair, 2, 7, 12)
    fire(pair, 102, 2)
    second = LINKS+320
    for cpu in pair.both:
        cpu.write(voice + field("EscoLink.parameters.tx_length"), "H", 60)
        cpu.regs[VOICE+24] = 60 << 22
        cpu.write(CURRENT, "I", 0)
        cpu.write(TIMER, "B", 0)
        for i, link in enumerate((LINKS, second)):
            define(cpu, link + field("RadioLink.activity"), i, 32)
            cpu.write(link + field("RadioLink.link_flags"), "B", 0)
            cpu.write(link + field("RadioLink.state"), "B", 1)
        for entries in ((STATE, LINKS, second),
                        (HEAD, radio_link("activity.entry"),
                         second + field("RadioLink.activity.entry"))):
            for i, entry in enumerate(entries):
                cpu.write(entry, "II", entries[(i+1) % 3], entries[i-1])

    for single, requested, interval in product((False, True), (0, 1), (6, 12)):
        for cpu in pair.both:
            cpu.write(second + field("RadioLink.link_flags"), "B", 4 if single else 0)
            cpu.write(voice + field("EscoLink.pending_yields"), "B", requested)
            cpu.write(voice + field("EscoLink.parameters.interval"), "BB", interval, 4)
        yielded = pair.call("radio_voice_yield", LINKS, result=True, budget=50000)
        require(yielded == (requested and not single), "Yield to a second non-TWS link")
        require(pair.factory.read(voice + field("EscoLink.pending_yields"), "B") ==
                (requested-yielded,), "Consume the window once")
    for cpu in pair.both:
        cpu.write(second + field("RadioLink.link_flags"), "B", 0)
    # Both the SCO and eSCO retry paths request a one-slot limit. Only
    # active ACL peers still using multi-slot packets receive the message.
    for state, age in product((0, 1), (20, 21)):
        for cpu in pair.both:
            cpu.write(voice + field("EscoLink.type"), "BBB", state*2, state, age)
            cpu.write(voice + field("EscoLink.pending_yields"), "B", 0)
            cpu.write(radio_link("max_slots"), "B", 5)
            cpu.write(second + field("RadioLink.state"), "B", state)
            cpu.write(second + field("RadioLink.max_slots"), "B", 3)
        pair.call("radio_voice_retry", LINKS, budget=50000)
        require(pair.factory.read(voice + field("EscoLink.slot_request_age"), "B") == (age % 21,),
                "Periodic slot request")
        if age == 21:
            for peer in ((LINKS, second) if state else (LINKS,)):
                pair.call("task_wait", DATA+192, result=True, budget=15000)
                require(pair.factory.read(DATA+192, "4I") == (0x400001, peer, 6, 1),
                        "Request one ACL slot for each eligible link")

    for count in (10, 9, 8, 0):
        for cpu in pair.both:
            cpu.write(radio_link("schedule_delay"), "B", count)
        pair.call("radio_voice_tick", LINKS, budget=50000)
        require(pair.factory.events == pair.rebuilt.events, "Voice arbitration")
    for state, mode, interval, window in product((0, 1, 255), (0, 2), (6, 12), (2, 4)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = 3000
            cpu.write(voice + field("EscoLink.type"), "BBB", mode, state, 21)
            cpu.write(voice + field("EscoLink.pending_yields"), "B", 1)
            cpu.write(voice + field("EscoLink.parameters.interval"), "BB", interval, window)
            cpu.write(radio_link("max_slots"), "B", 1)
            cpu.write(second + field("RadioLink.max_slots"), "B", 1)
        pair.call("radio_voice_retry", LINKS, budget=50000)
        require(pair.factory.events == pair.rebuilt.events, "Retry arbitration")
    retry_handoff(pair, voice, second)
    return pair.results()


def retry_handoff(pair, voice, second):
    # The previous owner starts a retry. A slot-clock read or the sequence
    # check publishes a different eSCO owner while the callback is running.
    active = pair.call("bt_malloc", size("EscoLink"), result=True)
    timer = pair.call("slot_timer_allocate", result=True)
    require(active and timer < 8, "Replacement eSCO link and timer")
    for mode, state, interval, elapsed, single in (
            (2, 0, 12, 2400, False), (2, 0, 12, 2402, False), (2, 0, 12, 2402, True),
            (2, 1, 12, 0, False), (2, 0, 6, 0, False), (0, 0, 6, 0, False)):
        trigger = VOICE+24 if state else CLOCK
        for cpu in pair.both:
            cpu.regs[CLOCK] = 3000
            cpu.write(second + field("RadioLink.link_flags"), "B", 4 if single else 0)
            cpu.write(second + field("RadioLink.supervision_start"), "I", 3000-elapsed)
            cpu.write(voice + field("EscoLink.type"), "BBB", mode, state, 21)
            cpu.write(voice + field("EscoLink.pending_yields"), "BB", int(interval == 6), 1)
            cpu.write(voice + field("EscoLink.parameters.interval"), "BB", interval, 4)
            cpu.store(active, cpu.load(voice, size("EscoLink")))
            cpu.write(active + field("EscoLink.retry_timer"), "B", timer)
            cpu.write(active + field("EscoLink.retry_state"), "B", 0)
            cpu.write(active + field("EscoLink.pending_yields"), "B", 0)

            def change(address, width, write, value, cpu=cpu):
                if address == trigger and not write:
                    cpu.write(radio_link("esco"), "I", active)
                return cpu.mmio(address, width, write, value)

            cpu.cpu.set_mmio(change)
        pair.call("radio_voice_retry", LINKS, budget=50000)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            require(cpu.read(radio_link("esco"), "I") == (cpu.at(active),),
                    "Changed owner during retry")
            require(cpu.read(voice + field("EscoLink.slot_request_age"), "B") == (21,),
                    "No slot request on the previous owner")
            if state:
                require(cpu.read(active + field("EscoLink.retry_state"), "BB") == (255, 0),
                        "Finish sequence on current owner")
            elif not mode:
                require(cpu.read(active + field("EscoLink.slot_request_age"), "B") == (0,),
                        "Limit slots after yielding")
                require(cpu.regs[SLOTS+4+timer*4] == 3002, "Rearm the current owner's retry")
            elif interval == 6:
                require(cpu.read(active + field("EscoLink.retry_state"), "B") == (255,),
                        "Finish short retry after yielding")
            else:
                toggle = 2 if elapsed > 2400 and not single else 0
                require(cpu.read(voice + field("EscoLink.retry_state"), "B") == (1,) and
                        cpu.read(voice + field("EscoLink.window_reduction"), "B") == (1,),
                        "The first window was entered on the previous owner")
                require(cpu.read(active + field("EscoLink.window_reduction"), "B") == (toggle,),
                        "Adjust the current retry window")
                require(cpu.regs[SLOTS+4+timer*4] == 3004-toggle, "Retry deadline on current timer")
            cpu.write(radio_link("esco"), "I", voice)
    pair.call("slot_timer_release", timer)
    pair.call("bt_free", active)
