"""Synchronous packet mapping, DMA banks and slot timer handoff."""

from itertools import product

from diff_classic_start import VOICE
from diff_classic_clock import CLOCK, STATE, SLOTS, fire
from diff_discovery import DATA
from diff_exchange import BASE, EXCHANGE, FRAMES
from diff_radio_rx import ReceivePort, expect_radio_assert
from diff_sniff import FIRST, LINKS, SECOND, setup
from machine import require


def compare(elf, app):
    pair = setup(elf, app)
    for type_id in range(256):
        pair.call("radio_voice_type", 0x1E268D2, type_id, result=True)
    for i in (0, 1, 2):
        pair.call("radio_voice_disable", 0x1E22FB8, i)
    for mask in (0, 1, 2, 3, 7):
        pair.call("radio_voice_slots", 0x1E22FDC, mask)
    for interval, timing, offset in product((2, 4, 6, 12, 24), (0, 2), range(2)):
        for cpu in pair.both:
            cpu.write(LINKS+256, "I", DATA)
            cpu.write(DATA+54, "BBB", timing, offset, interval)
            cpu.write(FRAMES+48, "I", 11)
        for now in (0, 1, 2, 5, 6, 14, 1000, 0x3ffffff, 0x7ffffff):
            for cpu in pair.both:
                cpu.regs[CLOCK] = now
            pair.call("radio_voice_delay", 0x1E2601C, LINKS, result=True)
    trim_shared_queues(pair)
    return pair.results()


def trim_shared_queues(pair):
    # Each synchronous radio link has its own queue. The controller
    # counts packets and consumes its drop budget across both links.
    heads = DATA+24, DATA+104+24
    for i, connection in enumerate((FIRST, SECOND)):
        voice = heads[i]-24
        for cpu in pair.both:
            cpu.store(voice, bytes(104))  # EscoLink and EscoConnection
            cpu.write(connection+124, "I", voice+76)
            cpu.write(voice+100, "I", connection)
            cpu.write(LINKS+320*i+256, "I", voice)
            cpu.write(heads[i], "II", heads[i], heads[i])

    def queue(i):
        packet = pair.call("receive_alloc", 0x1E1DE40, i, 32, result=True)
        require(packet, "Synchronous RX packet")
        pair.call("receive_enqueue", 0x1E1DEA6, heads[i], packet)
        return packet

    def trim(first, second):
        pair.call("radio_voice_trim", 0x1E1F734, budget=50000)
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


def check_voice_timer(pair, voice, callback, address, link=LINKS):
    for cpu in pair.both:
        index, = cpu.read(voice, "B")
        require(index < 8, "Voice timer allocated")
        context, handler = cpu.read(STATE+16+8*index, "II")
        require(context == link and handler == cpu.symbols.get(callback, address),
                "The ACL link is the timer context for " + callback)


def open_voice(pair, link_type, transmit, receive, *, bases=(EXCHANGE,)*4, lengths=(32, 60),
               link=LINKS):
    tx_length, rx_length = lengths
    for cpu in pair.both:
        cpu.regs[CLOCK] = 100
        cpu.reads[BASE] = list(bases)
        if link == LINKS:
            cpu.write(FRAMES+12, "BB", 3, 0)
            cpu.write(FRAMES+48, "I", 4)
        cpu.write(DATA, "10BHH", 9, 0x72, 2, 4, 12, 2, transmit, receive, 2, 0, tx_length, rx_length)
    pair.call("radio_voice_open", 0x1E26904, link, DATA, link_type, budget=50000)
    voice, = pair.factory.read(link+256, "I")
    require(voice and not pair.factory.reads[BASE], "Synchronous link and DMA base sampling")
    require(pair.factory.read(voice+3, "B") == (link_type & 255,), "Stored link type")
    check_voice_timer(pair, voice, "radio_voice_anchor", 0x1E2633A, link)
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
    rx, tx = pair.factory.read(voice+32, "II"), pair.factory.read(voice+40, "II")
    for i in (0, 1):
        require(pair.factory.load(tx[i]+24, rx_length) == b"\xaa"*rx_length,
                "Initial voice sample")
        require(pair.factory.regs[VOICE+12] >> (16*i) & 65535 == tx[i]+24-bases[3-i], "TX address")
        require(pair.factory.regs[VOICE+16] >> (16*i) & 65535 == rx[i]+32-bases[1-i], "RX address")
    return voice


def compare_links(elf, app):
    pair = setup(elf, app)
    pair.call("radio_voice_close", 0x1E2306A, LINKS)
    pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    for link_type, tx, rx, lengths in ((0, 0, 2, (32, 60)), (0, 1, 1, (32, 60)),
                                       (2, 7, 12, (32, 60)), (2, 38, 61, (32, 60)),
                                       (2, 44, 55, (32, 60)), (2, 38, 13, (60, 30)),
                                       (2, 13, 38, (30, 60))):
        voice = open_voice(pair, link_type, tx, rx, lengths=lengths)
        require(pair.factory.read(STATE+96, "B") == (7,), "Two voice timers")
        require(pair.factory.regs[SLOTS+8] == 102, "Initial delay")
        fire(pair, 102, 2)
        check_voice_timer(pair, voice, "radio_voice_tick", 0x1E2605A)
        require(pair.factory.read(voice+5, "B") == (20,), "First voice anchor")
        extra = pair.call("bt_malloc", 0x1E1C952, 20, result=True)
        pending = pair.call("transmit_alloc", 0x1E1CB4C, 30, result=True)
        for cpu in pair.both:
            cpu.write(voice+72, "I", extra)
            cpu.write(voice+48, "I", pending)
        packet = pair.call("receive_alloc", 0x1E1DE40, 0, 30, result=True)
        pair.call("receive_enqueue", 0x1E1DEA6, voice+24, packet)
        packet = pair.call("transmit_alloc", 0x1E1CB4C, 30, result=True)
        pair.call("list_add_tail", 0x1E0E274, packet+12, voice+16)
        pair.call("radio_voice_close", 0x1E2306A, LINKS, budget=50000)
        require(pair.factory.read(STATE+96, "B") == (1,), "Voice timers released")
        require(pair.factory.read(LINKS+256, "I") == (0,), "Synchronous link released")
    # Model a change of owner while slot_timer_release runs with IRQs
    # enabled. The old link is back by the time DMA cleanup starts.
    # The type field is a byte, but packet selection tests the full argument.
    voice = open_voice(pair, 0x100, 38, 61, bases=tuple(EXCHANGE+i*4 for i in range(4)))
    replacement = DATA+96

    def watch(cpu):
        released = []
        cpu.store(replacement, cpu.load(voice, 76))
        cpu.write(replacement, "BB", 7, 6)

        def release(index, *_):
            released.append(index)
            cpu.write(LINKS+256, "I", replacement if len(released) == 1 else voice)

        cpu.hook(cpu.symbols.get("slot_timer_release", 0x1E21B6A), release)
        return released

    trace = [watch(cpu) for cpu in pair.both]
    pair.call("radio_voice_close", 0x1E2306A, LINKS, budget=50000)
    require(trace == [[1, 6], [1, 6]], "Voice timer owner after first release")
    require(pair.factory.read(replacement, "BB") == (0, 6), "Timer cleared on current owner")
    counts, reached = pair.results()

    # Less than one EscoLink remains in the controller's 3 KiB pool.
    pair = setup(elf, app, ReceivePort)
    for cpu in pair.both:
        cpu.write(DATA, "10BHH", 9, 0x72, 2, 4, 12, 2, 7, 12, 2, 0, 32, 60)
    require(pair.call("bt_malloc", 0x1E1C952, 2960, result=True), "Reserve the TX pool")
    expect_radio_assert(pair, "radio_voice_open", 0x1E26904, LINKS, DATA, 2)
    require(pair.factory.read(LINKS+256, "I") == (0,), "No partial voice link published")
    calls, covered = pair.results()
    return counts + calls, reached | covered


def compare_packets(elf, app):
    from diff_discovery import CONNECTIONS

    pair = setup(elf, app)
    pair.windows += ((0x4f70, 2),)
    for cpu in pair.both:
        require(cpu.read(0x4f70, "BB") == (0, 0x55), "Initial mSBC sequence and previous bank")
    pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    voice = open_voice(pair, 2, 7, 12)
    fire(pair, 102, 2)
    for cpu in pair.both:
        cpu.write(CONNECTIONS+124, "I", DATA)
        cpu.write(voice+6, "B", 0)
    for size in (30, 60):
        remaining = pair.call("radio_voice_space", 0x1E26054, 0, size, result=True)
        require(remaining == pair.call("receive_available", 0x1E1F6D0, 0, size, result=True),
                "Synchronous payload capacity")
    for n, (last, bank, timing, sco, air) in enumerate(product(
            (0, 1, 0x55), (0, 1), (0, 4096), (0, 8), (2, 3))):
        size = 30 if air == 3 and n & 2 else 60
        if n % 8 == 0:
            queued = pair.call("transmit_alloc", 0x1E1CB4C, 60, result=True)
            pair.call("list_add_tail", 0x1E0E274, queued+12, voice+16)
        for cpu in pair.both:
            cpu.regs[CLOCK] = 100+n
            cpu.regs[VOICE] = 0x10000+bank
            cpu.regs[VOICE+4], cpu.regs[VOICE+20] = timing, sco
            cpu.regs[VOICE+24] = size << 22
            cpu.write(voice+60, "B", air)
            cpu.write(voice+62, "HH", size, size)
            cpu.write(voice+67, "B", 0)
            cpu.write(0x4f71, "B", last)
        packet, = pair.factory.read(voice+32+4*bank, "I")
        if n == 0:
            fire(pair, pair.factory.regs[SLOTS+8], 2)
        else:
            pair.call("radio_voice_tick", 0x1E2605A, LINKS, budget=50000)
        valid = int(last != bank and (not timing or sco != 0))
        require(pair.factory.read(voice+67, "B") == (valid,), "Synchronous receive count")
        require(pair.factory.load(packet+28, 4) == bytes([0, 0, 0 if valid else 32, size]),
                "Synchronous packet header")
        if n % 8 == 0:
            require(pair.factory.read(voice+40+4*bank, "I") == (queued,), "Rotate queued packet")
        pair.call("radio_voice_retry", 0x1E25E94, LINKS, budget=50000)
        pair.call("radio_voice_retry", 0x1E25E94, LINKS, budget=50000)
        if n % 2:
            pair.call("radio_voice_trim", 0x1E1F734, budget=50000)
    tick_handoff(pair, voice)
    pair.call("radio_voice_close", 0x1E2306A, LINKS, budget=50000)
    counts, reached = pair.results()
    for quota in (2, 1):
        calls, covered = voice_pressure(elf, app, quota)
        counts += calls
        reached.update(covered)
    return counts, reached


def voice_pressure(elf, app, quota):
    pair = setup(elf, app, ReceivePort)
    pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    voice = open_voice(pair, 2, 7, 12)
    fire(pair, 102, 2)
    for cpu in pair.both:
        cpu.regs[VOICE] = 0x10000
        cpu.regs[VOICE+24] = 60 << 22
        cpu.write(voice+4, "B", 0)
        cpu.write(voice+56, "BB", 6, 4)
    # No other link can take the six-slot interval. Rearm at the
    # end of the four-slot retransmission window.
    pair.call("radio_voice_retry", 0x1E25E94, LINKS, budget=50000)
    require(pair.factory.read(voice+4, "B") == (1,) and pair.factory.regs[SLOTS+12] == 106,
            "Voice retry window")

    # The two initial DMA packets use 184 bytes. Both quotas force a
    # trim. Only the 2% limit allows another bank to be allocated.
    pair.call("receive_limit", 0x1E1F346, 0, quota)
    first, second = pair.factory.read(voice+32, "II")
    if quota == 1:
        expect_radio_assert(pair, "radio_voice_tick", 0x1E2605A, LINKS)
    else:
        pair.call("radio_voice_tick", 0x1E2605A, LINKS, budget=50000)
    current, other = pair.factory.read(voice+32, "II")
    require(current != first and bool(current) == (quota == 2) and other == second,
            "Rotate only the completed RX bank")
    require(pair.factory.read(voice+10, "B") == (1,), "Record yield even on allocation failure")
    return pair.results()


def tick_handoff(pair, voice):
    # The owner at entry retains its timer and both DMA banks. A new
    # owner arrives while reading the clock for the next anchor.
    active = pair.call("bt_malloc", 0x1E1C952, 76, result=True)
    timer = pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    require(active and timer < 8, "Concurrent eSCO timer")
    packet, = pair.factory.read(voice+32, "I")
    retry, = pair.factory.read(voice+1, "B")
    for cpu in pair.both:
        cpu.regs[CLOCK] = 100
        cpu.regs[VOICE] = 0x10000
        cpu.regs[VOICE+24] = 60 << 22
        cpu.write(voice+2, "B", 2)
        cpu.write(voice+62, "HH", 60, 60)
        cpu.store(active, cpu.load(voice, 76))
        cpu.write(active, "B", timer)
        for queue in (active+16, active+24):
            cpu.write(queue, "II", queue, queue)

    def handoff(cpu):
        samples = 0

        def change(address, width, write, value):
            nonlocal samples
            if address == CLOCK and not write:
                samples += 1
                if samples == 1:
                    cpu.write(LINKS+256, "I", active)
                elif samples == 2:
                    # The slot count has already been sampled for this retry.
                    cpu.write(voice+2, "B", 1)
            return cpu.mmio(address, width, write, value)

        return change

    for cpu in pair.both:
        cpu.cpu.set_mmio(handoff(cpu))
    pair.call("radio_voice_tick", 0x1E2605A, LINKS, budget=50000)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(LINKS+256, "I") == (active,), "Owner changed during clock read")
        require(cpu.read(voice+32, "I") != (packet,) and cpu.read(active+32, "I") == (packet,),
                "Rotate the original receive bank")
        require(cpu.regs[SLOTS+4+timer*4] == 0, "Leave the new owner's timer alone")
        require(cpu.regs[SLOTS+4+retry*4] == 104, "Use slot count from before timer setup")
        cpu.write(LINKS+256, "I", voice)
    pair.call("slot_timer_release", 0x1E21B6A, timer)
    pair.call("bt_free", 0x1E1E05C, active)


def compare_schedule(elf, app):
    from diff_activity import CURRENT, HEAD, TIMER, define

    pair = setup(elf, app)
    pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    voice = open_voice(pair, 2, 7, 12)
    fire(pair, 102, 2)
    second = LINKS+320
    for cpu in pair.both:
        cpu.write(voice+62, "H", 60)
        cpu.regs[VOICE+24] = 60 << 22
        cpu.write(CURRENT, "I", 0)
        cpu.write(TIMER, "B", 0)
        for i, link in enumerate((LINKS, second)):
            define(cpu, link+200, i, 32)
            cpu.write(link+39, "B", 0)
            cpu.write(link+10, "B", 1)
        for entries in ((STATE, LINKS, second), (HEAD, LINKS+216, second+216)):
            for i, entry in enumerate(entries):
                cpu.write(entry, "II", entries[(i+1) % 3], entries[i-1])

    for single, requested, interval in product((False, True), (0, 1), (6, 12)):
        for cpu in pair.both:
            cpu.write(second+39, "B", 4 if single else 0)
            cpu.write(voice+10, "B", requested)
            cpu.write(voice+56, "BB", interval, 4)
        yielded = pair.call("radio_voice_yield", 0x1E25E2C, LINKS, result=True, budget=50000)
        require(yielded == (requested and not single), "Yield to a second non-TWS link")
        require(pair.factory.read(voice+10, "B") == (requested-yielded,), "Consume the window once")
    for cpu in pair.both:
        cpu.write(second+39, "B", 0)
    # Both the SCO and eSCO retry paths request a one-slot limit. Only
    # active ACL peers still using multi-slot packets receive the message.
    for state, age in product((0, 1), (20, 21)):
        for cpu in pair.both:
            cpu.write(voice+3, "BBB", state*2, state, age)
            cpu.write(voice+10, "B", 0)
            cpu.write(LINKS+185, "B", 5)
            cpu.write(second+10, "B", state)
            cpu.write(second+185, "B", 3)
        pair.call("radio_voice_retry", 0x1E25E94, LINKS, budget=50000)
        require(pair.factory.read(voice+5, "B") == (age % 21,), "Periodic slot request")
        if age == 21:
            for peer in ((LINKS, second) if state else (LINKS,)):
                pair.call("task_wait", 0x2646, DATA+192, result=True, budget=15000)
                require(pair.factory.read(DATA+192, "4I") == (0x400001, peer, 6, 1),
                        "Request one ACL slot for each eligible link")

    for count in (10, 9, 8, 0):
        for cpu in pair.both:
            cpu.write(LINKS+28, "B", count)
        pair.call("radio_voice_tick", 0x1E2605A, LINKS, budget=50000)
        require(pair.factory.events == pair.rebuilt.events, "Voice arbitration")
    for state, mode, interval, window in product((0, 1, 255), (0, 2), (6, 12), (2, 4)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = 3000
            cpu.write(voice+3, "BBB", mode, state, 21)
            cpu.write(voice+10, "B", 1)
            cpu.write(voice+56, "BB", interval, window)
            cpu.write(LINKS+185, "B", 1)
            cpu.write(second+185, "B", 1)
        pair.call("radio_voice_retry", 0x1E25E94, LINKS, budget=50000)
        require(pair.factory.events == pair.rebuilt.events, "Retry arbitration")
    retry_handoff(pair, voice, second)
    return pair.results()


def retry_handoff(pair, voice, second):
    # The previous owner starts a retry. A slot-clock read or the sequence
    # check publishes a different eSCO owner while the callback is running.
    active = pair.call("bt_malloc", 0x1E1C952, 76, result=True)
    timer = pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    require(active and timer < 8, "Replacement eSCO link and timer")
    for mode, state, interval, elapsed, single in (
            (2, 0, 12, 2400, False), (2, 0, 12, 2402, False), (2, 0, 12, 2402, True),
            (2, 1, 12, 0, False), (2, 0, 6, 0, False), (0, 0, 6, 0, False)):
        trigger = VOICE+24 if state else CLOCK
        for cpu in pair.both:
            cpu.regs[CLOCK] = 3000
            cpu.write(second+39, "B", 4 if single else 0)
            cpu.write(second+60, "I", 3000-elapsed)
            cpu.write(voice+3, "BBB", mode, state, 21)
            cpu.write(voice+10, "BB", int(interval == 6), 1)
            cpu.write(voice+56, "BB", interval, 4)
            cpu.store(active, cpu.load(voice, 76))
            cpu.write(active+1, "B", timer)
            cpu.write(active+4, "B", 0)
            cpu.write(active+10, "B", 0)

            def change(address, width, write, value, cpu=cpu):
                if address == trigger and not write:
                    cpu.write(LINKS+256, "I", active)
                return cpu.mmio(address, width, write, value)

            cpu.cpu.set_mmio(change)
        pair.call("radio_voice_retry", 0x1E25E94, LINKS, budget=50000)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            require(cpu.read(LINKS+256, "I") == (active,), "Changed owner during retry")
            require(cpu.read(voice+5, "B") == (21,), "No slot request on the previous owner")
            if state:
                require(cpu.read(active+4, "BB") == (255, 0), "Finish sequence on current owner")
            elif not mode:
                require(cpu.read(active+5, "B") == (0,), "Limit slots after yielding")
                require(cpu.regs[SLOTS+4+timer*4] == 3002, "Rearm the current owner's retry")
            elif interval == 6:
                require(cpu.read(active+4, "B") == (255,), "Finish short retry after yielding")
            else:
                toggle = 2 if elapsed > 2400 and not single else 0
                require(cpu.read(voice+4, "B") == (1,) and cpu.read(voice+11, "B") == (1,),
                        "The first window was entered on the previous owner")
                require(cpu.read(active+11, "B") == (toggle,), "Adjust the current retry window")
                require(cpu.regs[SLOTS+4+timer*4] == 3004-toggle, "Retry deadline on current timer")
            cpu.write(LINKS+256, "I", voice)
    pair.call("slot_timer_release", 0x1E21B6A, timer)
    pair.call("bt_free", 0x1E1E05C, active)
