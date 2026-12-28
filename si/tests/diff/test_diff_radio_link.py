"""Release Classic radio links with outstanding DMA and queue ownership."""

from addresses import at, field, size
from machine import require
from test_diff_classic_clock import CLOCK, STATE
from test_diff_discovery import DATA, DESCRIPTOR, PEER, define, setup
from test_diff_exchange import ALLOCATED, BASE
from test_diff_voice import open_voice


def open_link(pair, index, role):
    link = pair.call("heap_zero", size("RadioLink"), result=True)
    frame = pair.call("radio_frame_alloc", result=True)
    require(link and frame, "Link and frame")
    for cpu in pair.both:
        cpu.write(link + field("RadioLink.index"), "BB", index, 255)
        cpu.write(link + field("RadioLink.link_flags"), "B", role << 3)
        cpu.store(link + field("RadioLink.address"), PEER if not index else PEER[::-1])
        cpu.write(link + field("RadioLink.frame"), "I", frame)
        cpu.write(frame + field("RadioFrame.mode"), "B", index+1)
        for head in (link + field("RadioLink.received"), link + field("RadioLink.control"),
                     link + field("RadioLink.user")):
            cpu.write(head, "II", head, head)
        define(cpu, link + field("RadioLink.activity"), 1, 32)
    pair.call("list_add_tail", link, STATE)
    pair.call("activity_add", link + field("RadioLink.activity"))
    return link


def pending(pair, link, banks, shared):
    def transmit():
        return pair.call("transmit_alloc", 30, result=True)

    def receive():
        return pair.call("receive_alloc", 0, 48, result=True)

    def allocate(length):
        return pair.call("bt_malloc", length, result=True)

    change = allocate(size("RadioRoleSwitch"))
    page = allocate(size("Page")) if banks & 1 else 0
    scan = allocate(size("PageScan")) if banks & 2 else 0
    timer = pair.call("slot_timer_allocate", result=True)
    rx = receive()
    first = transmit() if banks & 1 else 0
    second = first if shared else transmit() if banks & 2 else 0
    for cpu in pair.both:
        cpu.write(change + field("RadioRoleSwitch.page"), "II", page, scan)
        cpu.write(link + field("RadioLink.afh_timer"), "B", timer)
        cpu.write(link + field("RadioLink.rx"), "IIII", rx, first, second, change)
    for kind in (3, 1, 3, 2):
        ptr = transmit()
        for cpu in pair.both:
            cpu.write(ptr + field("TransmitPacket.llid"), "B", kind)
        pair.call("radio_enqueue", link, ptr)
        pair.call("receive_enqueue", link + field("RadioLink.received"), receive())


def test_radio_link(elf, app):
    pair = setup(elf, app)

    def check_count(expected):
        multiple = pair.call("radio_multiple_links", result=True)
        require(multiple == expected, "Only active non-TWS links count")

    def pool_space():
        return tuple(pair.call("buffer_largest", pool, result=True)
                     for pool in (at("acl_tx_pool"), at("acl_rx_pool")))

    # With only one descriptor live, also exercise a partially completed
    # role switch. For retransmission the two banks share a packet.
    initial = pool_space()
    for banks, shared in ((0, False), (1, False), (2, False), (3, False), (3, True)):
        check_count(False)
        first = open_link(pair, 0, 0)
        check_count(False)
        second = open_link(pair, 1, 1)
        frame, = pair.factory.read(second + field("RadioLink.frame"), "I")
        for active, tws in ((True, False), (True, True), (False, False), (True, False)):
            for cpu in pair.both:
                cpu.write(second + field("RadioLink.frame"), "I", frame if active else 0)
                cpu.write(second + field("RadioLink.link_flags"), "B", 8 | (tws << 2))
            check_count(active and not tws)
        pending(pair, first, banks, shared)
        if shared:
            open_voice(pair, 2, 7, 12, link=first)
        for cpu in pair.both:
            cpu.write(at("baseband", "addresses"), "BB", 6, 16)
            cpu.write(second + field("RadioLink.test"), "I", DATA)
            cpu.store(DATA, bytes(size("TestMode")))
        pair.call("radio_receive_limit", 0x101, 25)
        require(pair.factory.read(at("acl_rx_quotas", "[1]"), "B") == (25,),
                "Link index is one byte")
        pair.call("radio_link_release", 0)
        require(pair.factory.read(at("acl_rx_quotas", "[1]"), "B") == (100,), "Quota reset")
        pair.call("radio_link_release", first, budget=50000)
        require(pair.factory.read(at("baseband", "addresses"), "B") == (4,),
                "Master address released")
        require(pair.factory.read(STATE, "II") == (second, second), "Second link retained")
        pair.call("radio_link_release", second, budget=50000)
        require(pair.factory.read(at("baseband", "addresses"), "B") == (4,),
                "Remote address retained")
        require(pair.factory.read(STATE, "II") == (STATE, STATE), "Link list empty")
        require(pair.factory.read(ALLOCATED, "B") == (0,), "Frames returned")
        require(pool_space() == initial, "Released link retained packet storage")
        pair.call("radio_idle_disable")
    return pair.results()


def test_open(elf, app):
    pair = setup(elf, app)
    pair.windows += ((DATA, 28), (DESCRIPTOR, 52))
    for role, tws in ((0, False), (1, False), (1, True)):
        for cpu in pair.both:
            cpu.write(at("classic_device", "supervision_timeout"), "H", 1500)
            cpu.regs[CLOCK] = 511
        links = []
        for index in (0, 1):
            frame = pair.call("radio_frame_alloc", result=True)
            peer = PEER if not index else PEER[::-1]
            delta = -101 if role else 255
            timeout = 1 if index else 1500
            slots = timeout * 1000 // 625
            if index:
                pair.call("radio_receive_limit", 0, 100)
            clocked, published = {}, {}
            for cpu in pair.both:
                cpu.write(DATA, "B", index+1)
                cpu.store(DATA+4, peer)
                cpu.write(DATA+24, "I", 0x2508)
                cpu.write(frame + field("RadioFrame.mode"), "B", index+1)
                if index and tws:
                    cpu.write(links[0] + field("RadioLink.link_flags"), "B", (role << 3) | 4)

                def sample(address, width, write, value, cpu=cpu):
                    # The link enters the live list disarmed. A new timeout
                    # arriving with the clock sample applies to both RX banks.
                    if not write and address in (CLOCK, BASE):
                        link, = cpu.read(at("baseband", "links.previous"), "I")
                        if address == CLOCK and cpu not in clocked:
                            clocked[cpu] = cpu.read(link + field("RadioLink.supervision_timeout"),
                                                    "HI")
                            cpu.write(at("classic_device", "supervision_timeout"), "H", timeout)
                        if address == BASE and cpu not in published:
                            published[cpu] = cpu.read(link + field("RadioLink.supervision_timeout"),
                                                      "HI")
                    return cpu.mmio(address, width, write, value)

                cpu.cpu.set_mmio(sample)
            pair.call("radio_open_link", frame, DATA, role, delta & 0xffffffff, budget=50000)
            for cpu in pair.both:
                cpu.cpu.set_mmio(cpu.mmio)
            require(list(clocked.values()) == [(0, 0)] * 2, "Fresh link supervision disarmed")
            require(list(published.values()) == [(slots, 511)] * 2,
                    "Supervision active before RX starts")
            link, = pair.factory.read(at("baseband", "links.previous"), "I")
            links.append(link)
            require(pair.factory.read(link + field("RadioLink.index"), "BBB") == (index, 255, 2),
                    "Link index and state")
            require(pair.factory.read(link + field("RadioLink.last_bit_offset"), "h") == (delta,),
                    "Bit offset")
            require(pair.factory.read(link + field("RadioLink.supervision_timeout"), "HI") ==
                    (slots, 511), "Supervision clock")
            require(pair.factory.load(link + field("RadioLink.address"), 6) == peer, "Peer address")
            require(pair.factory.read(link + field("RadioLink.device_class"), "I") == (0x2508,),
                    "Class of device")
            require(pair.factory.read(link + field("RadioLink.frame"), "I") == (frame,),
                    "Frame ownership")
            require(pair.call("task_wait", DESCRIPTOR, result=True) == 13,
                    "Link open notification")
            require(pair.factory.read(DESCRIPTOR, "IIII") == (0x400001, link, 1, role), "Link role")
            if index:
                expected = 100 if tws else 70
                require(pair.factory.read(at("acl_rx_quotas"), "B") == (expected,),
                        "Non-TWS quota reduction")

        for cpu in pair.both:
            cpu.regs[CLOCK] = 1025
        for link in links:
            pair.call("radio_refresh_supervision", link)
            require(pair.factory.read(link + field("RadioLink.supervision_start"), "I") == (1025,),
                    "Refreshed supervision")
            for cpu in pair.both:
                cpu.reads[CLOCK] = list(range(1025, 1037))
            pair.call("radio_link_release", link, budget=50000)
            for cpu in pair.both:
                cpu.reads.clear()
        require(pair.factory.read(ALLOCATED, "B") == (0,), "Connections closed")
    return pair.results()
