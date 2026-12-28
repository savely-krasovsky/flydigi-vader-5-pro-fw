"""Release Classic radio links with outstanding DMA and queue ownership."""

from diff_classic_clock import CLOCK, STATE
from diff_discovery import DATA, DESCRIPTOR, DEVICE, PEER, define, setup
from diff_exchange import ALLOCATED, BASE
from diff_voice import open_voice
from machine import require


def open_link(pair, index, role):
    link = pair.call("heap_zero", 0x1E2E520, 280, result=True)
    frame = pair.call("radio_frame_alloc", 0x1E21888, result=True)
    require(link and frame, "Link and frame")
    for cpu in pair.both:
        cpu.write(link+8, "BB", index, 255)
        cpu.write(link+39, "B", role << 3)
        cpu.store(link+187, PEER if not index else PEER[::-1])
        cpu.write(link+228, "I", frame)
        cpu.write(frame+12, "B", index+1)
        for head in (link+232, link+240, link+248):
            cpu.write(head, "II", head, head)
        define(cpu, link+200, 1, 32)
    pair.call("list_add_tail", 0x1E0E274, link, STATE)
    pair.call("activity_add", 0x1E04E50, link+200)
    return link


def pending(pair, link, banks, shared):
    def transmit():
        return pair.call("transmit_alloc", 0x1E1CB4C, 30, result=True)

    def receive():
        return pair.call("receive_alloc", 0x1E1DE40, 0, 48, result=True)

    def allocate(length):
        return pair.call("bt_malloc", 0x1E1C952, length, result=True)

    change = allocate(12)
    page = allocate(116) if banks & 1 else 0
    scan = allocate(124) if banks & 2 else 0
    timer = pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    rx = receive()
    first = transmit() if banks & 1 else 0
    second = first if shared else transmit() if banks & 2 else 0
    for cpu in pair.both:
        cpu.write(change+4, "II", page, scan)
        cpu.write(link+9, "B", timer)
        cpu.write(link+260, "IIII", rx, first, second, change)
    for kind in (3, 1, 3, 2):
        ptr = transmit()
        for cpu in pair.both:
            cpu.write(ptr+6, "B", kind)
        pair.call("radio_enqueue", 0x1E220DE, link, ptr)
        pair.call("receive_enqueue", 0x1E1DEA6, link+232, receive())


def compare(elf, app):
    pair = setup(elf, app)

    def check_count(expected):
        multiple = pair.call("radio_multiple_links", 0x1E221F2, result=True)
        require(multiple == expected, "Only active non-TWS links count")

    def pool_space():
        return tuple(pair.call("buffer_largest", 0x1E2AF84, pool, result=True)
                     for pool in (0xA95C, 0xB55C))

    # With only one descriptor live, also exercise a partially completed
    # role switch. For retransmission the two banks share a packet.
    initial = pool_space()
    for banks, shared in ((0, False), (1, False), (2, False), (3, False), (3, True)):
        check_count(False)
        first = open_link(pair, 0, 0)
        check_count(False)
        second = open_link(pair, 1, 1)
        frame, = pair.factory.read(second+228, "I")
        for active, tws in ((True, False), (True, True), (False, False), (True, False)):
            for cpu in pair.both:
                cpu.write(second+228, "I", frame if active else 0)
                cpu.write(second+39, "B", 8 | (tws << 2))
            check_count(active and not tws)
        pending(pair, first, banks, shared)
        if shared:
            open_voice(pair, 2, 7, 12, link=first)
        for cpu in pair.both:
            cpu.write(STATE+98, "BB", 6, 16)
            cpu.write(second+276, "I", DATA)
            cpu.store(DATA, bytes(36))
        pair.call("radio_receive_limit", 0x1E23996, 0x101, 25)
        require(pair.factory.read(0x114C8, "B") == (25,), "Link index is one byte")
        pair.call("radio_link_release", 0x1E2399C, 0)
        require(pair.factory.read(0x114C8, "B") == (100,), "Quota reset")
        pair.call("radio_link_release", 0x1E2399C, first, budget=50000)
        require(pair.factory.read(STATE+98, "B") == (4,), "Master address released")
        require(pair.factory.read(STATE, "II") == (second, second), "Second link retained")
        pair.call("radio_link_release", 0x1E2399C, second, budget=50000)
        require(pair.factory.read(STATE+98, "B") == (4,), "Remote address retained")
        require(pair.factory.read(STATE, "II") == (STATE, STATE), "Link list empty")
        require(pair.factory.read(ALLOCATED, "B") == (0,), "Frames returned")
        require(pool_space() == initial, "Released link retained packet storage")
        pair.call("radio_idle_disable", 0x1E04DBE)
    return pair.results()


def compare_open(elf, app):
    pair = setup(elf, app)
    pair.windows += ((DATA, 28), (DESCRIPTOR, 52))
    for role, tws in ((0, False), (1, False), (1, True)):
        for cpu in pair.both:
            cpu.write(DEVICE+60, "H", 1500)
            cpu.regs[CLOCK] = 511
        links = []
        for index in (0, 1):
            frame = pair.call("radio_frame_alloc", 0x1E21888, result=True)
            peer = PEER if not index else PEER[::-1]
            delta = -101 if role else 255
            timeout = 1 if index else 1500
            slots = timeout * 1000 // 625
            if index:
                pair.call("radio_receive_limit", 0x1E23996, 0, 100)
            clocked, published = {}, {}
            for cpu in pair.both:
                cpu.write(DATA, "B", index+1)
                cpu.store(DATA+4, peer)
                cpu.write(DATA+24, "I", 0x2508)
                cpu.write(frame+12, "B", index+1)
                if index and tws:
                    cpu.write(links[0]+39, "B", (role << 3) | 4)

                def sample(address, width, write, value, cpu=cpu):
                    # The link enters the live list disarmed. A new timeout
                    # arriving with the clock sample applies to both RX banks.
                    if not write and address in (CLOCK, BASE):
                        link, = cpu.read(STATE+4, "I")
                        if address == CLOCK and cpu not in clocked:
                            clocked[cpu] = cpu.read(link+58, "HI")
                            cpu.write(DEVICE+60, "H", timeout)
                        if address == BASE and cpu not in published:
                            published[cpu] = cpu.read(link+58, "HI")
                    return cpu.mmio(address, width, write, value)

                cpu.cpu.set_mmio(sample)
            pair.call("radio_open_link", 0x1E23FF6, frame, DATA, role, delta & 0xffffffff, budget=50000)
            for cpu in pair.both:
                cpu.cpu.set_mmio(cpu.mmio)
            require(list(clocked.values()) == [(0, 0)] * 2, "Fresh link supervision disarmed")
            require(list(published.values()) == [(slots, 511)] * 2,
                    "Supervision active before RX starts")
            link, = pair.factory.read(STATE+4, "I")
            links.append(link)
            require(pair.factory.read(link+8, "BBB") == (index, 255, 2), "Link index and state")
            require(pair.factory.read(link+50, "h") == (delta,), "Bit offset")
            require(pair.factory.read(link+58, "HI") == (slots, 511), "Supervision clock")
            require(pair.factory.load(link+187, 6) == peer, "Peer address")
            require(pair.factory.read(link+196, "I") == (0x2508,), "Class of device")
            require(pair.factory.read(link+228, "I") == (frame,), "Frame ownership")
            require(pair.call("task_wait", 0x2646, DESCRIPTOR, result=True) == 13,
                    "Link open notification")
            require(pair.factory.read(DESCRIPTOR, "IIII") == (0x400001, link, 1, role), "Link role")
            if index:
                expected = 100 if tws else 70
                require(pair.factory.read(0x114C4, "B") == (expected,), "Non-TWS quota reduction")

        for cpu in pair.both:
            cpu.regs[CLOCK] = 1025
        for link in links:
            pair.call("radio_refresh_supervision", 0x1E2422A, link)
            require(pair.factory.read(link+60, "I") == (1025,), "Refreshed supervision")
            for cpu in pair.both:
                cpu.reads[CLOCK] = list(range(1025, 1037))
            pair.call("radio_link_release", 0x1E2399C, link, budget=50000)
            for cpu in pair.both:
                cpu.reads.clear()
        require(pair.factory.read(ALLOCATED, "B") == (0,), "Connections closed")
    return pair.results()
