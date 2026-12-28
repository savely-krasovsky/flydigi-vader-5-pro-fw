"""Inject Classic DMA completions and discovery alarms through vector 27."""

from collections import Counter
from itertools import product

from addresses import at, field, size
from machine import MEMSET, require
from memory import BASE as RAM_BASE
from ram_order import RAM_SIZE
from stack_trace import StackPair
from test_diff_classic_clock import CLOCK, STATE
from test_diff_classic_sleep import CLEAR, CONTROL, MASK, STATUS
from test_diff_discovery import (ALARM, DATA, DESCRIPTOR, INFO, INQUIRY, INQUIRY_SCAN, PAGE,
                                 PAGE_SCAN, PEER, REQUEST, RSSI, RX_EIR, SEARCH, DiscoveryPort,
                                 event, setup)
from test_diff_exchange import ALLOCATED, BASE, EXCHANGE, FRAMES, PHASE, radio_frame
from test_diff_lmp_release import connected
from test_diff_radio_rx import deliver, fill, setup as prepare
from test_diff_sniff import FIRST, LINKS, classic

RX, TIMEOUT = 2, 512
GOOD = 0x8f00
RX_WINDOW = 0x1C0028
TEST_PATTERN = 0x1C00D0
LAST = at("classic_exchange", "last_clock")


class IrqPort(DiscoveryPort):
    # Discovery owners, DMA descriptors, ACL pools and active link records.
    ordered_windows = (*DiscoveryPort.ordered_windows, (INFO, SEARCH+4-INFO),
                       (EXCHANGE, size("ClassicExchange")),
                       (at("acl_tx_pool"), size("acl_tx_pool")),
                       (at("acl_rx_pool"), size("acl_rx_pool")),
                       (STATE, size("Baseband")), (at("classic_rx_resumed"), 4),
                       (FIRST, size("connections")))


def run_irq(cpu, flags, now, *, advance=False):
    cpu.regs[STATUS] = flags
    cpu.regs[CLEAR] = 0
    cpu.regs[CLOCK] = now
    if advance:
        cpu.reads[CLOCK] = [(now+i) & 0x7ffffff for i in range(24)]
    cpu.interrupt(27, budget=100000)


def fire(pair, flags, now, *, advance=False):
    for cpu in pair.both:
        run_irq(cpu, flags, now, advance=advance)
    pair.check("Classic receive interrupt")
    for cpu in pair.both:
        cpu.reads.clear()


def receive(pair, frame, status, now, *, bank=0, bit=110, header=0, advance=False):
    for cpu in pair.both:
        cpu.write(frame + field("RadioFrame.rx_toggle"), "BB", bank ^ 1, bank)
        cpu.write(frame + field("RadioFrame.rx_status[0]")+2*bank, "H", status)
        cpu.write(frame + field("RadioFrame.rx_header[0]")+2*bank, "H", header)
        cpu.write(frame + field("RadioFrame.rx_clock_low"), "I", now)
        cpu.write(frame + field("RadioFrame.rx_bit"), "H", bit)
        cpu.write(frame + field("RadioFrame.rx_control[0]")+bank, "B", 1)
    fire(pair, RX, now, advance=advance)


def fhs(peer=PEER, *, extended=False, clock=0x54321, address=3):
    lap = int.from_bytes(peer[:3], "little")
    bits = 0x376543210 | lap << 34 | extended << 58 | 2 << 60
    bits |= int.from_bytes(peer[3:], "little") << 64 | 0x2508 << 88
    bits |= address << 112 | (clock >> 1) << 115
    return bits.to_bytes(18, "little")


def inquiry_scan_handoff(pair, scan, frame, now):
    # The response started on the active scan. A replacement selected
    # during the clock latch must not inherit the previous timestamp.
    pending = pair.call("bt_malloc", size("InquiryScan"), result=True)
    pair.bind_request(INQUIRY_SCAN, pending)
    next_frame = pair.call("radio_frame_alloc", result=True)
    require(pending and next_frame, "Two inquiry scan frames")
    for cpu in pair.both:
        cpu.store(pending, cpu.load(scan, size("InquiryScan")))
        cpu.write(pending + field("InquiryScan.rx_clock"), "I", 0)
        cpu.write(pending + field("InquiryScan.frame"), "I", next_frame)

        def select(address, width, write, value, cpu=cpu):
            if address == CLOCK and not write:
                cpu.write(INQUIRY_SCAN, "I", pending)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(select)
    receive(pair, frame, GOOD, now)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(INQUIRY_SCAN, "I") == (pending,), "Replaced inquiry scan")
        require(cpu.read(scan + field("InquiryScan.rx_clock"), "I") == (now,) and
                cpu.read(pending + field("InquiryScan.rx_clock"), "I") == (0,),
                "Timestamp belongs to the responding scan")
        cpu.write(INQUIRY_SCAN, "I", scan)
    pair.call("radio_frame_release", next_frame)
    pair.call("bt_free", pending)


def test_classic_irq(elf, app):
    pair = setup(elf, app, IrqPort)
    for flags in (0, 1, 2, 4, 512, 1024, 2048, 4095):
        fire(pair, flags, 123)
        require(pair.factory.regs[CLEAR] == flags & 0xe07, "Classic IRQ acknowledgement")
    pair.call("radio_start_inquiry_scan", 25)
    scan, = pair.factory.read(INQUIRY_SCAN, "I")
    frame, = pair.factory.read(scan + field("InquiryScan.frame"), "I")
    for status in (0, 0x8000, 0x8f01, 0x8f02, GOOD):
        receive(pair, frame, status, status+1)
        require(pair.factory.read(scan + field("InquiryScan.substate"), "B") ==
                (int(status == GOOD),), "Inquiry scan response")
    require(pair.factory.read(scan + field("InquiryScan.rx_clock"), "I") == (GOOD+1,),
            "Inquiry clock sampled")
    fire(pair, RX, 0x10000)
    require(pair.factory.read(scan + field("InquiryScan.rx_clock"), "I") == (GOOD+1,),
            "Repeated completion suppressed")
    next_clock = GOOD + 1 + 0x10000
    receive(pair, frame, GOOD, next_clock)
    require(pair.factory.read(LAST + 4*((frame-FRAMES)//size("RadioFrame")), "I") == (next_clock,),
            "A new high half distinguishes completions with identical low bits")
    inquiry_scan_handoff(pair, scan, frame, next_clock+1)
    fire(pair, TIMEOUT, next_clock+2)
    require(pair.factory.read(scan, "B") == (3,), "Inquiry scan suspended")

    # Cancel only the discovery alarm. Leave the other completion
    # sources enabled and preserve pending acknowledgements.
    for cpu in pair.both:
        cpu.regs[MASK] = TIMEOUT | RX | 1
        cpu.regs[CLEAR] = RX
    pair.call("discovery_cancel_alarm")
    require(pair.factory.regs[MASK] == (RX | 1) and pair.factory.regs[CLEAR] == (RX | TIMEOUT),
            "Discovery alarm cancellation")
    return pair.results()


def test_inquiry(elf, app):
    pair = setup(elf, app, IrqPort)
    for cpu in pair.both:
        cpu.write(DATA, "I", 0x9e8b33)
        cpu.regs[RSSI] = 0x0711
    pair.call("radio_start_inquiry", DATA, 20000, 0)
    item, = pair.factory.read(INQUIRY, "I")
    frame, = pair.factory.read(item + field("Inquiry.frame"), "I")
    for i in range(30):
        peer = bytes([i]) + PEER[1:]
        for cpu in pair.both:
            cpu.store(item + field("Inquiry.fhs"), fhs(peer))
        receive(pair, frame, GOOD | 2, 10+2*i, bank=i & 1)
        result = event(pair)
        require(result[:3] == b"\x22\x0f\x01" and result[3:9] == peer, "Inquiry result")
        if not i:
            fire(pair, TIMEOUT, 10)
            receive(pair, frame, GOOD | 2, 9)
            require(event(pair) is None, "Duplicate address")
        fire(pair, TIMEOUT, 11+2*i)
    # The 30th CRC is 0x6353. It aliases both bytes, then the limit is decremented.
    require(pair.factory.read(item + field("Inquiry.received"), "H") == (0x6253,),
            "Full inquiry history")
    counts, reached = pair.results()

    # A response can complete the inquiry by count or by time. The
    # result precedes the completion event even after the deadline.
    for limit, now in ((1, 8600), (0, 14000)):
        pair = setup(elf, app, IrqPort)
        pair.call("radio_start_inquiry", DATA, 8000, limit)
        item, = pair.factory.read(INQUIRY, "I")
        frame, = pair.factory.read(item + field("Inquiry.frame"), "I")
        for cpu in pair.both:
            cpu.store(item + field("Inquiry.fhs"), fhs())
        receive(pair, frame, GOOD | 3, 5)
        require(event(pair) is None, "Ignore a non-FHS response")
        for clock, train in ((4200, 1), (8400, 0)):
            fire(pair, TIMEOUT, clock)
            require(pair.factory.read(item + field("Inquiry.substate"), "BB") == (0, train),
                    "Alternate inquiry trains")
        receive(pair, frame, GOOD | 2, now, advance=True)
        require(event(pair)[:9] == b"\x22\x0f\x01" + PEER, "Last inquiry result")
        require(event(pair) == b"\x01\x01\x00" and pair.factory.read(INQUIRY, "I") == (0,),
                "Inquiry complete")
        calls, covered = pair.results()
        counts += calls
        reached.update(covered)
    return counts, reached


def inquiry_requests(elf, app, extended):
    pair = setup(elf, app, IrqPort)
    pair.call("radio_start_inquiry", DATA, 20000, 0)
    active, = pair.factory.read(INQUIRY, "I")
    frame, = pair.factory.read(active + field("Inquiry.frame"), "I")
    pending = pair.call("bt_malloc", size("Inquiry"), result=True)
    pair.bind_request(INQUIRY, pending)
    next_frame = pair.call("radio_frame_alloc", result=True)
    require(pending and next_frame, "Two inquiries with distinct frames")
    for cpu in pair.both:
        cpu.store(active + field("Inquiry.fhs"), fhs(PEER, extended=extended))
    return pair, active, frame, pending, next_frame


def inquiry_agc_handoff(elf, app):
    # Advance the existing request while the RSSI sample is taken.
    # The receiver increments that state, even after the owner changes.
    pair, active, frame, pending, next_frame = inquiry_requests(elf, app, True)
    for cpu in pair.both:
        cpu.store(pending, cpu.load(active, size("Inquiry")))
        cpu.write(pending + field("Inquiry.frame"), "I", next_frame)

        def select(address, width, write, value, cpu=cpu):
            if address == RSSI and not write:
                cpu.write(INQUIRY, "I", pending)
                cpu.write(active + field("Inquiry.substate"), "B", 1)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(select)
    receive(pair, frame, GOOD | 2, 19)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(INQUIRY, "I") == (pending,), "Replaced inquiry during RSSI sample")
        require(cpu.read(active + field("Inquiry.substate"), "B") == (2,) and
                cpu.read(pending + field("Inquiry.substate"), "B") == (0,),
                "Advance only the request that supplied the FHS")
    return pair.results()


def inquiry_result_handoff(elf, app, extended, *, supported=True):
    pair, active, frame, pending, next_frame = inquiry_requests(elf, app, extended)
    if extended:
        receive(pair, frame, GOOD | 2, 10)

    # Switch at the FHS alarm or the EIR buffer release. The callback
    # and history use the new request, but the old result holds the FHS.
    complete = 0x1DF7260
    payload = bytes(reversed(range(240)))
    traces = []
    for cpu in pair.both:
        cpu.store(pending, cpu.load(active, size("Inquiry")))
        cpu.write(pending + field("Inquiry.frame"), "I", next_frame)
        cpu.store(pending + field("Inquiry.result.remote.peer"), PEER[::-1])
        cpu.store(pending + field("Inquiry.eir"), payload)
        cpu.write(pending + field("Inquiry.complete"), "I", complete)
        trace = []
        traces.append(trace)

        def select(address, width, write, value, cpu=cpu, trace=trace):
            if write and address == (RX_EIR if extended else ALARM):
                if cpu.read(INQUIRY, "I") == (active,):
                    trace.append(cpu.read(active + field("Inquiry.substate"), "B")[0])
                    cpu.write(INQUIRY, "I", pending)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(select)
        cpu.hook(complete, lambda result, *_, trace=trace: trace.append(result) or 0)
    kind = 3 if supported else 1
    receive(pair, frame, GOOD | (kind if extended else 2), 11, bank=1, header=16 << 3)
    for cpu, trace in zip(pair.both, traces):
        cpu.cpu.set_mmio(cpu.mmio)
        if not supported:
            require(trace == [1], "Release an unsupported EIR before marking it ready")
            require(cpu.read(active + field("Inquiry.substate"), "B") == (2,) and
                    cpu.read(pending + field("Inquiry.substate"), "B") == (1,),
                    "Rearm the owner of the unsupported packet")
            continue
        require(trace == [2 if extended else 0, active + field("Inquiry.result")],
                f"Inquiry ownership {trace}")
        require(cpu.read(pending + field("Inquiry.received"), "B") == (1,) and
                cpu.load(active + field("Inquiry.result.remote.peer.address"), 6) == PEER,
                "Report the old peer and count it on the new request")
        if extended:
            data, count = cpu.read(active + field("Inquiry.result.eir"), "IH")
            require(count == 16 and cpu.load(data, count) == payload[:count],
                    "Read the extension from the current DMA request")
    return pair.results()


def test_extended(elf, app):
    pair = setup(elf, app, IrqPort)
    pair.call("radio_start_inquiry", DATA, 30000, 0)
    item, = pair.factory.read(INQUIRY, "I")
    frame, = pair.factory.read(item + field("Inquiry.frame"), "I")
    extension = bytes(range(240))
    # The same two six-bit fields are used for an inquiry result and
    # for the packet receiver. The other bits do not contribute.
    samples = ((0x0711, -28), (0xC0C0, 8), (0xE0FF, -119), (0xFFFF07D1, -28))
    for kind in range(17):
        reading, expected = samples[kind % len(samples)]
        peer = bytes([kind]) + PEER[1:]
        for cpu in pair.both:
            cpu.store(item + field("Inquiry.fhs"), fhs(peer, extended=True))
            cpu.store(item + field("Inquiry.eir"), extension)
            cpu.regs[RSSI] = reading
        receive(pair, frame, GOOD | 2, 30+3*kind)
        require(pair.factory.read(item + field("Inquiry.substate"), "B") == (1,),
                "Awaiting extended result")
        require(pair.factory.read(item + field("Inquiry.result.remote.rssi"), "b") == (expected,),
                f"Measured RSSI {reading:#x}")
        status = GOOD | kind if kind < 16 else 0x8003
        receive(pair, frame, status, 31+3*kind, bank=1, header=240 << 3)
        packet = event(pair)
        if kind in (3, 4, 10, 11, 14, 15):
            require(packet and packet[0] == 47 and packet[3:9] == peer, "Extended inquiry event")
            require(packet[17:] == extension[:48], "EIR data on the host")
        else:
            require(packet is None, "Invalid extension")
        fire(pair, TIMEOUT, 32+3*kind)
    # Leave room for a short host event, but less than a 240-byte
    # extension, in the shared 3 KiB pool. Keep the ordinary FHS result.
    for cpu in pair.both:
        cpu.store(item + field("Inquiry.fhs"), fhs(extended=True))
    receive(pair, frame, GOOD | 2, 90)
    busy = pair.call("bt_malloc", 2376, result=True)
    require(busy, "Reserve the transmit pool")
    receive(pair, frame, GOOD | 3, 91, bank=1, header=240 << 3)
    require(pair.factory.read(item + field("Inquiry.result.eir"), "IH") == (0, 0),
            "No extended response buffer")
    require(event(pair)[:9] == b"\x22\x0f\x01" + PEER, "Report the peer without EIR")
    pair.call("bt_free", busy)
    counts, reached = pair.results()
    calls, covered = inquiry_agc_handoff(elf, app)
    counts += calls
    reached.update(covered)
    for extended, supported in ((False, True), (True, True), (True, False)):
        calls, covered = inquiry_result_handoff(elf, app, extended, supported=supported)
        counts += calls
        reached.update(covered)
    return counts, reached


def verify_link(pair, frame, peer, role):
    link, = pair.factory.read(STATE, "I")
    require(link != STATE and pair.factory.read(link + field("RadioLink.frame"), "I") == (frame,),
            "Discovery transfers frame")
    require(pair.factory.load(link + field("RadioLink.address"), 6) == peer, "Remote address")
    require(pair.factory.read(link + field("RadioLink.link_flags"), "B")[0] & 8 == role << 3,
            "Negotiated role")
    require(pair.factory.read(ALLOCATED, "B") == (1,), "One frame retained")
    pair.call("task_wait", DESCRIPTOR, result=True)
    require(pair.factory.read(DESCRIPTOR, "4I") == (0x400001, link, 1, role), "Link open event")
    return link


def scan_result_handoff(elf, app, accepting):
    pair = setup(elf, app, IrqPort)
    pair.call("radio_start_page_scan")
    active, = pair.factory.read(PAGE_SCAN, "I")
    frame, = pair.factory.read(active + field("PageScan.frame"), "I")
    pending = pair.call("bt_malloc", size("PageScan"), result=True)
    pair.bind_request(PAGE_SCAN, pending)
    require(pending, "Previous page scan")
    fire(pair, TIMEOUT, 1)
    receive(pair, frame, GOOD, 3)
    for cpu in pair.both:
        cpu.store(active + field("PageScan.fhs"), fhs())
    if accepting:
        receive(pair, frame, GOOD | 2, 7, bit=87)

    # The request selected for the response can change at the RX window
    # or acceptance alarm. The peer still belongs to the incoming frame.
    trigger = ALARM if accepting else RX_WINDOW
    for cpu in pair.both:
        cpu.store(pending, cpu.load(active, size("PageScan")))
        cpu.write(active + field("PageScan.remote.lt_address"), "B", 6)
        cpu.store(active + field("PageScan.remote.peer"), PEER[::-1])
        cpu.write(active + field("PageScan.rx_bit"), "H", 400)
        cpu.write(PAGE_SCAN, "I", pending)

        def select(address, width, write, value, cpu=cpu):
            if address == trigger and write == accepting:
                cpu.write(PAGE_SCAN, "I", active)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(select)
    if accepting:
        receive(pair, frame, GOOD | 1, 9, bank=1, bit=55)
    else:
        receive(pair, frame, GOOD | 2, 7, bit=87)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    if accepting:
        verify_link(pair, frame, PEER, 1)
    else:
        require(pair.factory.read(active + field("PageScan.substate"), "B") == (2,),
                "Advance the active scan")
        require(pair.factory.read(active + field("PageScan.rx_bit"), "H") == (400,),
                "Leave the next scan edge intact")
        require(pair.factory.read(pending + field("PageScan.rx_bit"), "H") == (87,),
                "Capture the original FHS edge")
        require(pair.factory.read(pending + field("PageScan.remote.peer.clock_offset"), "I") ==
                (0x54320-7+1,), "Correct peer clock")
        require(pair.factory.read(frame + field("RadioFrame.mode"), "B") == (3,),
                "Reply with the received LT_ADDR")
    return pair.results()


def test_scan(elf, app):
    counts, reached = Counter(), set()
    for bit, alarm in product((0, 87, 88, 400), (0, 1)):
        pair = setup(elf, app, IrqPort)
        for cpu in pair.both:
            cpu.store(at("hci_info", "address"), PEER[::-1])
        pair.call("radio_start_page_scan")
        scan, = pair.factory.read(PAGE_SCAN, "I")
        frame, = pair.factory.read(scan + field("PageScan.frame"), "I")
        fire(pair, TIMEOUT, 1)
        require(pair.factory.regs[ALARM] == 21, "Page scan guard")
        receive(pair, frame, 0x8002, 2)
        receive(pair, frame, GOOD, 3)
        require(pair.factory.read(scan + field("PageScan.substate"), "B") == (1,), "First page")
        fire(pair, TIMEOUT, 4)
        require(pair.factory.read(scan + field("PageScan.substate"), "B") == (0,),
                "Restart scan on timeout")
        receive(pair, frame, GOOD, 5, bank=1)
        receive(pair, frame, GOOD | 4, 6)
        for cpu in pair.both:
            cpu.store(scan + field("PageScan.fhs"), fhs())
        receive(pair, frame, GOOD | 2, 7, bit=bit)
        require(pair.factory.read(scan + field("PageScan.substate"), "B") == (2,), "FHS decoded")
        require(pair.factory.read(scan + field("PageScan.remote.peer.clock_offset"), "I") ==
                (0x54320-7+(bit < 88),), "FHS clock")
        if alarm:
            fire(pair, TIMEOUT, 8)
        receive(pair, frame, GOOD | 1, 9, bank=1, bit=55)
        require(pair.factory.read(PAGE_SCAN, "I") == (0,), "Scan released")
        verify_link(pair, frame, PEER, 1)
        counts += pair.counts
        reached.update(pair.factory.coverage())
    for accepting in (False, True):
        calls, covered = scan_result_handoff(elf, app, accepting)
        counts += calls
        reached.update(covered)
    return counts, reached


def page_train_handoff(pair, page, now):
    # An outgoing retry still owns the old frame and LT_ADDR. Once that
    # address is released, the new page chooses its next address.
    previous = pair.call("bt_malloc", size("Page"), result=True)
    pair.bind_request(PAGE, previous)
    frame = pair.call("radio_frame_alloc", result=True)
    address = pair.call("radio_allocate_address", result=True)
    current, = pair.factory.read(page + field("Page.lt_address"), "B")
    require(previous and frame and address == current+1, "Previous page has the next address")
    for cpu in pair.both:
        cpu.store(previous, cpu.load(page, size("Page")))
        cpu.write(previous + field("Page.lt_address"), "B", address)
        cpu.write(previous + field("Page.frame"), "I", frame)
        cpu.write(PAGE, "I", previous)

        def switch(register, width, write, value, cpu=cpu):
            if register == CLOCK and not write:
                cpu.write(PAGE, "I", page)
            return cpu.mmio(register, width, write, value)

        cpu.cpu.set_mmio(switch)
    fire(pair, TIMEOUT, now)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(previous + field("Page.train_clock"), "I") == (now,) and
                cpu.read(frame + field("RadioFrame.link_control[0]"), "H") == (0x4002,),
                "Retry the original frame")
        require(cpu.read(page + field("Page.lt_address"), "B") == (address,),
                "New page claims the released LT_ADDR")
    pair.call("radio_release_address", current)
    pair.call("radio_frame_release", frame)
    pair.call("bt_free", previous)


def page_completion_handoff(elf, app):
    pair = setup(elf, app, IrqPort)
    for cpu in pair.both:
        cpu.store(REQUEST, PEER)
        cpu.store(at("hci_info", "address"), PEER[::-1])
    pair.call("radio_start_page", 2, 0x8444)
    active, = pair.factory.read(PAGE, "I")
    frame, = pair.factory.read(active + field("Page.frame"), "I")
    receive(pair, frame, GOOD, 10)
    receive(pair, frame, GOOD, 11, bank=1)
    previous = pair.call("bt_malloc", size("Page"), result=True)
    pair.bind_request(PAGE, previous)
    require(previous, "Previous page")
    callback = 0x1DF7270
    for cpu in pair.both:
        cpu.store(previous, cpu.load(active, size("Page")))
        cpu.write(previous + field("Page.complete"), "I", callback)
        cpu.write(active + field("Page.frame"), "I", 0)
        cpu.write(PAGE, "I", previous)

        def complete(address, status, *_, cpu=cpu):
            cpu.events.append(("page", address, status))

        def select(address, width, write, value, cpu=cpu):
            if address == MASK and write and not value & TIMEOUT:
                cpu.write(PAGE, "I", active)
            return cpu.mmio(address, width, write, value)

        cpu.hook(callback, complete)
        cpu.cpu.set_mmio(select)
    stacks = StackPair(*pair.both, relocated=pair.relocated)
    receive(pair, frame, GOOD, 12)
    stacks.finish(tasks=0)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(("page", previous + field("Page.remote.peer"), 0) in cpu.events,
                "Complete the page that owned the alarm")
        require(cpu.read(previous + field("Page.frame"), "II") == (0, 0),
                "Retire the frame and callback")
    verify_link(pair, frame, PEER, 0)
    return pair.results()


def page_timeout_handoff(elf, app):
    # Both paths test for a callback before sampling the deadline, then
    # invoke the callback that owns the page after the clock latch.
    pair = setup(elf, app, IrqPort)
    for cpu in pair.both:
        cpu.write(at("classic_device", "page_timeout"), "H", 5)
        cpu.store(REQUEST, PEER)
    pair.call("radio_start_page", 1, 0)
    request, = pair.factory.read(PAGE, "I")
    frame, = pair.factory.read(request + field("Page.frame"), "I")
    callback = 0x1DF7270
    original = [cpu.read(request + field("Page.complete"), "I")[0] for cpu in pair.both]
    expired = ("timeout", request + field("Page.remote.peer"), -35 & 0xFFFFFFFF)
    for cpu in pair.both:
        armed = []

        def replace(address, width, write, value, cpu=cpu, armed=armed):
            if address == ALARM and write:
                armed.append(True)
            if address == CLOCK and not write and armed:
                cpu.write(request + field("Page.complete"), "I", callback)
                armed.clear()
            return cpu.mmio(address, width, write, value)

        def complete(address, status, *_, cpu=cpu):
            require(cpu.read(request + field("Page.complete"), "I") == (0,),
                    "Clear the callback before notification")
            cpu.events.append(("timeout", address, status))

        cpu.hook(callback, complete)
        cpu.cpu.set_mmio(replace)
    fire(pair, TIMEOUT, 145, advance=True)
    for cpu, previous in zip(pair.both, original):
        require(cpu.events.count(expired) == 1,
                "Page retry uses the replacement callback")
        cpu.write(request + field("Page.complete"), "I", previous)
    receive(pair, frame, GOOD, 160)
    for cpu in pair.both:
        require(cpu.events.count(expired) == 2,
                "Page RX uses the replacement callback")
    receive(pair, frame, GOOD, 170, bank=1)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(request + field("Page.complete"), "I") == (0,) and
                cpu.events.count(expired) == 2,
                "No further deadline checks after the callback is cleared")
    return pair.results()


def page_address_wrap(elf, app):
    # Swap requests at the clock latch. The old owner releases its valid
    # address before the replacement's byte counter wraps from 255 to 0.
    pair = setup(elf, app, IrqPort)
    for cpu in pair.both:
        cpu.store(REQUEST, PEER)
        cpu.write(at("classic_device", "page_timeout"), "H", 30000)
    pair.call("radio_start_page", 2, 0x8444)
    previous, = pair.factory.read(PAGE, "I")
    page = pair.call("bt_malloc", size("Page"), result=True)
    pair.bind_request(PAGE, page)
    for cpu in pair.both:
        cpu.store(page, cpu.load(previous, size("Page")))
        cpu.write(page + field("Page.lt_address"), "B", 255)

        def switch(register, width, write, value, cpu=cpu):
            if register == CLOCK and not write:
                cpu.write(PAGE, "I", page)
            return cpu.mmio(register, width, write, value)

        cpu.cpu.set_mmio(switch)
    fire(pair, TIMEOUT, 2200)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(page + field("Page.lt_address"), "B") == (0,) and
                cpu.read(at("baseband", "addresses"), "B") == (1,),
                "Increment the replacement address as a byte")
    return pair.results()


def test_page(elf, app):
    pair = setup(elf, app, IrqPort)
    for cpu in pair.both:
        cpu.store(at("hci_info", "address"), PEER[::-1])
        cpu.store(REQUEST, PEER)
        cpu.write(at("classic_device", "page_timeout"), "H", 30000)
    pair.call("radio_start_page", 2, 0x8444)
    page, = pair.factory.read(PAGE, "I")
    frame, = pair.factory.read(page + field("Page.frame"), "I")
    page_train_handoff(pair, page, 2200)
    for i in range(2, 10):
        fire(pair, TIMEOUT, i*2200)
        require(pair.factory.read(page + field("Page.lt_address"), "B") == (i % 7 + 1,),
                "Next transport address")
    for i, status in enumerate((0x8001, GOOD, GOOD | 1, GOOD, GOOD)):
        receive(pair, frame, status, 20000+i, bank=i & 1)
    require(pair.factory.read(PAGE, "I") == (0,), "Page released")
    verify_link(pair, frame, PEER, 0)
    counts, covered = pair.results()
    for handoff in (page_completion_handoff, page_timeout_handoff, page_address_wrap):
        calls, reached = handoff(elf, app)
        counts += calls
        covered.update(reached)

    # When another link owns LT_ADDR 7 the retry after address 6
    # wraps to 1. A late RX must expire only the paging request.
    pair = setup(elf, app, IrqPort)
    for cpu in pair.both:
        cpu.store(REQUEST, PEER)
        cpu.write(at("classic_device", "page_timeout"), "H", 100)
    pair.call("radio_start_page", 1, 0)
    page, = pair.factory.read(PAGE, "I")
    frame, = pair.factory.read(page + field("Page.frame"), "I")
    for clock in range(10, 60, 10):
        fire(pair, TIMEOUT, clock)
    for cpu in pair.both:
        require(cpu.read(at("baseband", "addresses"), "B") == (1 << 6,), "Paging address")
        cpu.write(at("baseband", "addresses"), "B", (1 << 6) | (1 << 7))
    fire(pair, TIMEOUT, 60)
    require(pair.factory.read(page + field("Page.lt_address"), "B") == (1,),
            "Wrap around the occupied address")
    receive(pair, frame, GOOD, 161, advance=True)
    require(pair.factory.read(at("baseband", "addresses"), "B") == (1 << 7,) and
            pair.factory.read(PAGE, "I") == (0,),
            "Release only the expired paging address")
    require(event(pair) == bytes.fromhex("030b040000")+PEER+b"\1\0", "Late page response")
    calls, reached = pair.results()
    return calls + counts, reached | covered


def search_handoff(pair, search, frame):
    # The clock adjustment belongs to the channel sampled before the
    # scheduler changes frames. The first alarm can change the TX owner.
    replacement = pair.call("radio_frame_alloc", result=True)
    require(replacement and replacement != frame, "Spare discovery frame")
    for cpu in pair.both:
        cpu.write(search + field("RandomPage.channel"), "B", 2)

        def switch(address, width, write, value, cpu=cpu):
            if address == BASE and not write:
                cpu.write(search + field("RandomPage.channel"), "B", 0)
            if address == ALARM and write and value == 42:
                cpu.write(search + field("RandomPage.frame"), "I", replacement)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    fire(pair, TIMEOUT, 36)
    for cpu in pair.both:
        require(cpu.read(frame + field("RadioFrame.clock_offset_low"), "i") == (13-36,) and
                not cpu.regs[CONTROL] & (1 << 19),
                "Listening uses the channel sampled before selection")
        cpu.write(search + field("RandomPage.channel"), "B", 2)
    receive(pair, frame, GOOD, 40)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(frame + field("RadioFrame.clock_offset_low"), "i") == (11-40,),
                "Reply uses the previous channel")
        require(cpu.read(search + field("RandomPage.frame"), "I") == (replacement,),
                "Search owner changed")
        require(cpu.read(replacement + field("RadioFrame.link_control[0]"), "4H") ==
                (0x4003, 0x4003, 99, 99), "New TX owner")
        cpu.write(search + field("RandomPage.frame"), "I", frame)
    pair.call("radio_frame_release", replacement)
    receive(pair, frame, 0x8000, 41)
    fire(pair, TIMEOUT, 42)


def reuse_search_slot(pair, search):
    # At the link-open notification the search has been released. Allocate
    # its slot again, then resume the real notification with its arguments.
    allocations = []
    for cpu in pair.both:
        entry = cpu.symbols["controller_post_link"]
        allocate = cpu.symbols["bt_malloc"]

        def notify(link, count, event, role, cpu=cpu, entry=entry, allocate=allocate):
            require(link and (count, event, role) == (2, 1, 1), "Link open callback")
            require(cpu.read(SEARCH, "I") == (0,), "Search released before notification")
            core = cpu.cpu
            saved = core.r[:]
            ret, sp, psr = (core.get_reg(name) for name in ("rets", "sp", "psr"))
            core.del_breakpoint(entry)
            core.add_breakpoint(ret)
            core.set_reg(0, size("RandomPage"))
            core.pc = allocate
            cpu.resume(allocate, 5000, (ret,))
            require(core.r[0] == search and core.get_reg("sp") == sp, "Reused search allocation")
            allocations.append(core.r[0])
            for index, value in enumerate(saved):
                core.set_reg(index, value)
            core.set_reg("psr", psr)
            core.set_reg("rets", ret)
            core.pc = entry
            cpu.resume(entry, 10000, (ret,))
            core.del_breakpoint(ret)
            core.set_reg("rets", ret)

        cpu.hook(entry, notify)
    return allocations


def finish_search(pair, search, frame, reuse=False):
    # Both unused ends of the packed 27-bit clock are set.
    peer_clock = 0x5abcd02
    for cpu in pair.both:
        cpu.write(search + field("RandomPage.received[0]"), "B6s", 5, PEER[::-1])
        cpu.write(search + field("RandomPage.received[13]"), "I", (peer_clock << 2) | 0xe0000003)
    receive(pair, frame, GOOD, 60, bit=55)
    require(pair.factory.read(search + field("RandomPage.found"), "BB") == (5, 0),
            "Vendor response")
    if reuse:
        allocations = reuse_search_slot(pair, search)
    fire(pair, TIMEOUT, 62, advance=True)
    if reuse:
        require(allocations == [search, search], "TX pool slot claimed by both allocators")
    require(pair.factory.read(PHASE, "B") == (int(not reuse),), "Phase after search release")
    require(pair.factory.read(SEARCH, "I") == (0,), "Search released")
    require(pair.factory.read(frame + field("RadioFrame.clock_offset_low"), "I") ==
            (peer_clock-60+1,), "Vendor clock and bit carry")
    verify_link(pair, frame, PEER[::-1], 1)
    return pair.results()


def test_search(elf, app):
    pair = setup(elf, app, IrqPort)
    for freq in range(79):
        index = pair.call("radio_search_channel", freq, result=True)
        require(index == freq//2+40*(freq & 1), "Search frequency index")
    pair.call("radio_random_page", DATA, 5000)
    search, = pair.factory.read(SEARCH, "I")
    frame, = pair.factory.read(search + field("RandomPage.frame"), "I")
    for i in range(6):
        fire(pair, TIMEOUT, 5*i+1)
        if i == 2:
            # A missed reply on channel 2 returns to listening with
            # a clock offset of 10 slots instead of the transmit 11.
            receive(pair, frame, GOOD, 12)
            receive(pair, frame, 0x8000, 13)
            fire(pair, TIMEOUT, 14)
            require(pair.factory.read(search + field("RandomPage.found"), "BBB") == (2, 0, 2) and
                    pair.factory.read(frame + field("RadioFrame.clock_offset_low"), "i") ==
                    (10-14,), "Search reply timeout")
        fire(pair, TIMEOUT, 5*i+5)
        require(pair.factory.read(search + field("RandomPage.channel"), "B") == ((i+1) % 3,),
                "Search frequency cycle")
    search_handoff(pair, search, frame)
    for i, bit in enumerate((0, 83, 84, 450)):
        receive(pair, frame, GOOD, 50+3*i, bit=bit)
        require(pair.factory.read(search + field("RandomPage.found"), "BB") == (4, 1),
                "Search reply")
        require(pair.factory.read(frame + field("RadioFrame.bit_offset"), "H") == ((bit-83) % 625,),
                "Search phase")
        if i < 3:
            receive(pair, frame, 0x8000, 51+3*i)
            fire(pair, TIMEOUT, 52+3*i)
    counts, reached = finish_search(pair, search, frame)

    pair = setup(elf, app, IrqPort)
    pair.call("radio_random_page", DATA, 5000)
    search, = pair.factory.read(SEARCH, "I")
    frame, = pair.factory.read(search + field("RandomPage.frame"), "I")
    receive(pair, frame, GOOD, 50, bit=83)
    extra, coverage = finish_search(pair, search, frame, reuse=True)
    return counts+extra, reached | coverage


def deadline_handoff(pair, owner, record, now):
    # When the alarm is rearmed, a pending request supplies the deadline.
    # Extend its deadline as the clock is read and return ownership to
    # the active request, whose own timeout has already expired.
    timeout = field(f"{record}.timeout")
    active, = pair.factory.read(owner, "I")
    pending = pair.call("bt_malloc", size(record), result=True)
    pair.bind_request(owner, pending)
    require(active and pending, "Two discovery requests")
    for cpu in pair.both:
        cpu.store(pending, cpu.load(active, size(record)))

        def switch(address, width, write, value, cpu=cpu):
            if address == ALARM and write:
                cpu.write(owner, "I", pending)
            if address == CLOCK and not write and cpu.read(owner, "I") == (pending,):
                cpu.write(pending+timeout, "I", now+500)
                cpu.write(owner, "I", active)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    if owner == INQUIRY:
        frame, = pair.factory.read(active + field("Inquiry.frame"), "I")
        receive(pair, frame, GOOD | 1, now, advance=True)
    else:
        fire(pair, TIMEOUT, now, advance=True)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(pending+timeout, "I") == (now+500,) and cpu.read(owner, "I") == (active,),
                "Clock read keeps the pending deadline owner")
    pair.call("bt_free", pending)


def inquiry_train_handoff(pair):
    # The train calculation keeps the request and the frame sampled
    # before the clock read. The deadline is checked after the alarm.
    active, = pair.factory.read(INQUIRY, "I")
    pending = pair.call("bt_malloc", size("Inquiry"), result=True)
    pair.bind_request(INQUIRY, pending)
    frame = pair.call("radio_frame_alloc", result=True)
    require(active and pending and frame, "Pending inquiry with its own frame")
    for cpu in pair.both:
        cpu.store(pending, cpu.load(active, size("Inquiry")))
        cpu.write(pending + field("Inquiry.timeout"), "I", 6000)
        cpu.write(pending + field("Inquiry.frame"), "I", frame)

        def switch(address, width, write, value, cpu=cpu):
            if address == CLOCK and not write:
                cpu.write(INQUIRY, "I", pending)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    fire(pair, TIMEOUT, 5000)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(INQUIRY, "I") == (pending,), "New inquiry deadline is still ahead")
        require(cpu.read(active + field("Inquiry.train_clock"), "I") == (5000,) and
                cpu.read(active + field("Inquiry.substate"), "B") == (0,),
                "Advance the previous inquiry train")
        require(cpu.read(pending + field("Inquiry.train_clock"), "I") != (5000,) and
                cpu.read(frame + field("RadioFrame.format"), "B") == (0,),
                "Preserve the new inquiry train")
        cpu.write(INQUIRY, "I", active)
    pair.call("radio_frame_release", frame)
    pair.call("bt_free", pending)


def test_timeouts(elf, app):
    pair = setup(elf, app, IrqPort)
    for cpu in pair.both:
        cpu.write(at("classic_device", "page_timeout"), "H", 5)
        cpu.store(REQUEST, PEER)
    pair.call("radio_start_page", 1, 0)
    deadline_handoff(pair, PAGE, "Page", 99)
    fire(pair, TIMEOUT, 145, advance=True)
    require(pair.factory.read(PAGE, "I") == (0,), "Page timed out")
    require(event(pair) == bytes.fromhex("030b040000")+PEER+b"\1\0", "Page timeout event")
    pair.call("radio_start_inquiry", DATA, 2, 0)
    deadline_handoff(pair, INQUIRY, "Inquiry", 200)
    inquiry_train_handoff(pair)
    fire(pair, TIMEOUT, 5200, advance=True)
    require(event(pair) == b"\1\1\0", "Inquiry timeout event")
    pair.call("radio_random_page", DATA, 1)
    deadline_handoff(pair, SEARCH, "RandomPage", 5300)
    fire(pair, TIMEOUT, 5400, advance=True)
    # The search pointer was cleared before the address was read. Check
    # the complete event against the six bytes at its offset in low RAM.
    address = pair.factory.load(field("RandomPage.remote.peer.address"), 6)
    expected = bytes.fromhex("ef0b040000") + address + b"\1\0"
    require(pair.factory.read(SEARCH, "I") == (0,), "Search timed out")
    require(event(pair) == expected, "Search timeout address source")
    return pair.results()


def role_alarm_handoff(pair, link, switch, frame, bank):
    # Deliver the timeout for the prior page. The new alarm hands its
    # continuation to a different request, descriptor and TX bank.
    previous = pair.call("bt_malloc", size("RadioRoleSwitch"), result=True)
    page = pair.call("bt_malloc", size("Page"), result=True)
    old = pair.call("radio_frame_alloc", result=True)
    require(previous and page and old, "Two role switches with frames")
    active, = pair.factory.read(switch + field("RadioRoleSwitch.page"), "I")
    for cpu in pair.both:
        cpu.store(previous, cpu.load(switch, size("RadioRoleSwitch")))
        cpu.store(page, cpu.load(active, size("Page")))
        cpu.write(previous + field("RadioRoleSwitch.page"), "I", page)
        cpu.write(page + field("Page.frame"), "I", old)
        cpu.write(old + field("RadioFrame.tx_toggle"), "B", bank)
        cpu.write(link + field("RadioLink.role_switch"), "I", previous)
        cpu.write(link + field("RadioLink.frame"), "I", old)
        cpu.write(switch + field("RadioRoleSwitch.timeout"), "B", 0)

        def select(address, width, write, value, cpu=cpu):
            if address == ALARM and write:
                cpu.write(link + field("RadioLink.role_switch"), "I", switch)
                cpu.write(link + field("RadioLink.frame"), "I", frame)
                cpu.write(frame + field("RadioFrame.tx_toggle"), "B", bank ^ 1)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(select)
    fire(pair, TIMEOUT, 32)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(previous + field("RadioRoleSwitch.timeout"), "B") == (0,) and
                cpu.read(page + field("Page.substate"), "B") == (0,),
                "Only clear the previous timeout")
        require(cpu.read(active + field("Page.substate"), "B") == (1,) and
                cpu.read(frame + field("RadioFrame.link_control[0]")+2*(bank ^ 1), "H") ==
                (0x4011,),
                "Continue the new page on its active transmit bank")
    pair.call("radio_frame_release", old)
    pair.call("bt_free", page)
    pair.call("bt_free", previous)


def observe_role_release(pair, link, switch, scan):
    # Hold the two frees at the allocator boundary. The first call releases
    # the page or scan request. Move the owner record to another valid
    # allocation during this call and inspect the second argument.
    replacement = pair.call("bt_malloc", size("RadioRoleSwitch"), result=True)
    request, = pair.factory.read(switch + (8 if scan else 4), "I")
    require(replacement and request, "Role release allocations")
    releases = []
    for cpu in pair.both:
        calls = []
        releases.append(calls)

        def release(data, *_, cpu=cpu, calls=calls):
            calls.append(data)
            if len(calls) == 1:
                cpu.store(replacement, cpu.load(switch, size("RadioRoleSwitch")))
                cpu.write(link + field("RadioLink.role_switch"), "I", replacement)

        cpu.hook(cpu.symbols["bt_free"], release)
    return releases, [request, replacement]


def observe_scan_clock(pair, switch, request):
    # Only the scan record uses the callback window. The live clock
    # and descriptor remain in RAM and the radio ports stay mapped.
    mirror = 0x30000
    published = field("PageScan.remote.peer.clock_offset")
    traces = []
    for cpu in pair.both:
        trace = []
        traces.append(trace)
        cpu.write(switch + field("RadioRoleSwitch.scan"), "I", mirror)

        def observe(address, width, write, value, cpu=cpu, trace=trace):
            pos = address - mirror
            if not 0 <= pos <= size("PageScan") - width:
                if address == RX_WINDOW:
                    trace.append("set" if write else "get")
                return cpu.mmio(address, width, write, value)
            if pos == published:
                trace.append((width, value if write else None))
            if write:
                cpu.store(request+pos, value.to_bytes(width, "little"))
            else:
                return int.from_bytes(cpu.load(request+pos, width), "little")

        cpu.cpu.set_mmio(observe)
    return mirror, traces


def observe_role_sync(pair, switch, request, frame, bank, offset):
    _, traces = observe_scan_clock(pair, switch, request)
    receive(pair, frame, GOOD | 2, 31, bank=bank)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.write(switch + field("RadioRoleSwitch.scan"), "I", request)
    clock = 0x54320 - 31
    expected = [(4, clock), "set", "get"]
    if offset:
        clock += 2
        expected.append((4, clock))
    slots, phase = divmod(offset - 33, 625)
    if slots:
        expected.append((4, clock - slots))
    expected.append((4, None))
    require(traces == [expected, expected], f"Role sync clock publication {traces}")
    require(pair.factory.read(frame + field("RadioFrame.bit_offset"), "H") == (phase,),
            "Role sync bit offset")


def observe_role_poll(pair, switch, request, frame, bank):
    # The poll corrects the clock by two whole slots and carries the
    # negative bit offset into the next slot. Only the low byte is read
    # back for the phase. The release hook receives the mapped address.
    clock, = pair.factory.read(request + field("PageScan.remote.peer.clock_offset"), "I")
    mirror, traces = observe_scan_clock(pair, switch, request)
    receive(pair, frame, GOOD | 1, 47, bank=bank, bit=0x4005)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    expected = [(4, None), (4, clock - 1), (1, None)]
    require(traces == [expected, expected], f"Role poll clock publication {traces}")
    return mirror


def open_role(elf, app, scan, bank, offset, *, reserved_frames=0):
    pair, link = connected(elf, app, IrqPort, reserved_frames=reserved_frames)
    frame, = pair.factory.read(link + field("RadioLink.frame"), "I")
    pair.call("lmp_role_open", FIRST)
    change, = pair.factory.read(classic("role_switch"), "I")
    for cpu in pair.both:
        cpu.store(at("hci_info", "address"), PEER[::-1])
        cpu.write(frame + field("RadioFrame.mode"), "BBBB", 3, 0, bank ^ 1, bank)
        cpu.write(classic("role"), "B", 1-scan)
        cpu.write(classic("state"), "I", 32)
        cpu.write(link + field("RadioLink.link_flags"), "B", 8 if not scan else 0)
    if scan:
        pair.call("radio_role_scan", link, offset, budget=50000)
    else:
        pair.call("radio_role_page", link, offset, budget=50000)
    switch, = pair.factory.read(link + field("RadioLink.role_switch"), "I")
    return pair, link, frame, change, switch


def scan_clock_gap(elf, app, index, bank):
    # A rejected packet drains both banks. The next RX interrupt
    # sees a fresh frame clock before another bank reports ready.
    pair, _, frame, _, _ = open_role(elf, app, True, bank, 32, reserved_frames=index)
    require(frame == FRAMES + index*size("RadioFrame"), "Role scan frame reservation")
    receive(pair, frame, 0x8002, 28, bank=bank)
    status = frame + field("RadioFrame.rx_status_low") + 2*255
    control = frame + field("RadioFrame.link_control_low") + 2*255
    for cpu in pair.both:
        require(cpu.read(frame + field("RadioFrame.rx_control"), "BB") == (0, 0),
                "Role scan banks drained")
        require(cpu.read(control, "H") == (0,), "Unused RX pool halfword")
        cpu.write(frame + field("RadioFrame.rx_clock_low"), "I", 29)
        run_irq(cpu, RX, 29)
        if cpu.ram_order:
            observed = [e for e in cpu.ram_order.events if e[1] in (status, control)]
            require(observed == [("read", status, 2, 0), ("read", control, 2, 0),
                                 ("write", control, 2, 0x4000)], "Empty role scan bank accesses")
        require(cpu.read(control, "H") == (0x4000,), "Empty role scan bank enabled")
    pair.check("Classic receive interrupt")
    return pair


def test_roles(elf, app):
    counts, reached = Counter(), set()
    for index, bank in product(range(3), (0, 1)):
        pair = scan_clock_gap(elf, app, index, bank)
        counts += pair.counts
        reached.update(pair.factory.coverage())
    timing = [(offset, False) for offset in (0, 32, 33, 657, 658)]
    timing.append((32, True))
    for scan, timeout, bank, (offset, handoff) in product((0, 1), (0, 1), (0, 1), timing):
        pair, link, frame, change, switch = open_role(elf, app, scan, bank, offset)
        if handoff:
            releases, expected = observe_role_release(pair, link, switch, scan)
        if timeout:
            if not scan and not offset:
                role_alarm_handoff(pair, link, switch, frame, bank)
            else:
                fire(pair, TIMEOUT, 32)
            fire(pair, TIMEOUT, 48)
        elif scan:
            request, = pair.factory.read(switch + field("RadioRoleSwitch.scan"), "I")
            for cpu in pair.both:
                cpu.store(request + field("PageScan.fhs"), fhs())
            receive(pair, frame, 0x8002, 30, bank=bank)
            if bank:
                observe_role_sync(pair, switch, request, frame, bank, offset)
            else:
                receive(pair, frame, GOOD | 2, 31, bank=bank)
            require(pair.factory.read(request + field("PageScan.substate"), "B") == (1,),
                    "Scan sync packet")
            if offset == 0:
                fire(pair, TIMEOUT, 43)
                receive(pair, frame, GOOD | 2, 44, bank=bank)
            if handoff:
                expected[0] = observe_role_poll(pair, switch, request, frame, bank ^ 1)
            else:
                receive(pair, frame, GOOD | 1, 47, bank=bank ^ 1, bit=0x4005)
        else:
            receive(pair, frame, GOOD | 1, 30, bank=bank)
            receive(pair, frame, GOOD, 31, bank=bank)
            receive(pair, frame, GOOD, 32, bank=bank ^ 1)
        if handoff:
            require(releases == [expected, expected],
                    f"Role owner release {releases} != {expected}")
        require(pair.factory.read(link + field("RadioLink.role_switch"), "I") == (0,),
                "Role change buffers released")
        require(pair.factory.read(change + field("RoleSwitch.state"), "B") == (2+timeout,),
                "Role result")
        pair.call("task_wait", DESCRIPTOR, result=True)
        require(pair.factory.read(DESCRIPTOR, "4I") == (0x400001, link, 4, timeout), "Role report")
        counts += pair.counts
        reached.update(pair.factory.coverage())
    return counts, reached


def test_acl(elf, app):
    pair = prepare(elf, app)
    pair.call("list_add_tail", LINKS, STATE)
    for now in range(1, 31):
        data = b"\x1e\x00\x41\x00" + bytes(range(30))
        start = now & 1
        cut = 3 + now
        fill(pair, start, 2, data[:cut])
        fill(pair, start ^ 1, 1, data[cut:])
        for cpu in pair.both:
            cpu.write(ALLOCATED, "B", 1)
            cpu.write(radio_frame("rx_clock_low"), "I", now)
            # Keep RSSI inside the power control dead band.
            cpu.write(radio_frame("primary.rssi[2]"), "H", 16)
            cpu.write(radio_frame("rx_toggle"), "B", start)
        fire(pair, RX, now)
        require(pair.factory.read(LAST, "I") == (now,), "DMA clock consumed")
        deliver(pair, data)
    return pair.results()


class DutPort(IrqPort):
    # The first ACL link lives on the paged heap. Watch the final two
    # pointers through the MMU so that reloading the test owner is visible.
    OWNER = 0x2FAF4
    ordered_windows = (*IrqPort.ordered_windows, (OWNER, 8))

    def __init__(self, **options):
        super().__init__(**options)
        if self.ram_order is not None:
            self.ram_order.watch_pages(RAM_BASE, RAM_SIZE, self.spans)


def setup_test(elf, app, scenario, port=DutPort, *, packet_type=4):
    pair, link = connected(elf, app, port)
    frame, = pair.factory.read(link + field("RadioLink.frame"), "I")
    test = pair.call("lmp_malloc", size("TestMode"), result=True)
    for cpu in pair.both:
        if cpu.ram_order is not None and isinstance(cpu, DutPort):
            require(list(cpu.spans(link + field("RadioLink.role_switch"), 8)) ==
                    [(DutPort.OWNER, 8)], "DUT owner mapping")
        cpu.store(test, bytes(size("TestMode")))
        cpu.write(link + field("RadioLink.test"), "I", test)
        cpu.write(test, "7B", scenario, 0, 13, 47, 0, 2, packet_type)
        cpu.write(test + field("TestMode.data_length"), "H", 7)
        cpu.write(frame + field("RadioFrame.link_control"), "HH", 0x4004, 0x4004)
        cpu.write(frame + field("RadioFrame.tx_control"), "BB", 1, 1)
    pair.call("radio_test_configure", link)
    for bank in (0, 1):
        pair.call("radio_prepare_rx", link, bank)
        for cpu in pair.both:
            buffer, = cpu.read(link + field("RadioLink.rx_buffer[0]")+4*bank, "I")
            cpu.store(buffer, bytes(range(64)))
    return pair, link, frame, test


def observe_test_descriptor(elf, app):
    # The hardware pattern needs no payload copy. Route a single fresh
    # TX descriptor through the callback window and stop at enqueue, so
    # only the IRQ's header writes are observed.
    pair, link, frame, test = setup_test(elf, app, 4)
    packet = 0x30000
    traces = []
    for cpu in pair.both:
        trace = []
        traces.append(trace)
        cpu.write(frame + field("RadioFrame.tx_control[1]"), "B", 0)

        def observe(address, width, write, value, cpu=cpu, trace=trace):
            if not packet <= address < packet + field("TransmitPacket.data"):
                return cpu.mmio(address, width, write, value)
            require(write, "DUT packet read before enqueue")
            trace.append((address - packet, width, value))

        def clear(dst, byte, count, _, cpu=cpu, trace=trace):
            if dst != packet:
                return cpu.fill(dst, byte, count, 0)
            trace.append(("clear", count, byte))
            return dst

        def enqueue(item, queue, *_, trace=trace):
            trace.append(("enqueue", item, queue))

        cpu.cpu.set_mmio(observe)
        cpu.hook(MEMSET, clear)
        cpu.hook(cpu.symbols["transmit_alloc"], lambda *_: packet)
        cpu.hook(cpu.symbols["radio_test_enqueue"], enqueue)
    receive(pair, frame, GOOD, 1)
    kind, = pair.factory.read(test + field("TestMode.base_type"), "I")
    llid, packet_type, length, offset, event_after = (
        field(f"TransmitPacket.{name}")
        for name in ("llid", "packet_type", "length", "offset", "event_after"))
    expected = [("clear", size("TransmitPacket"), 0), (packet_type, 1, kind), (offset, 2, 0),
                (length, 2, 7), (event_after, 1, 0), (llid, 1, 2),
                ("enqueue", packet + field("TransmitPacket.queue"), link + field("RadioLink.user"))]
    require(traces == [expected, expected], f"DUT TX publication {traces}")
    return pair.results()


def test_test(elf, app):
    counts, reached = observe_test_descriptor(elf, app)
    # A fresh clock with both banks already rearmed consumes the
    # interrupt without copying a stale packet into the loopback queue.
    for bank in (0, 1):
        pair, link, frame, _ = setup_test(elf, app, 5)
        for cpu in pair.both:
            cpu.write(frame + field("RadioFrame.rx_toggle"), "B", bank)
            cpu.write(frame + field("RadioFrame.rx_control"), "BB", 0, 0)
            cpu.write(frame + field("RadioFrame.rx_clock_low"), "I", 30)
        fire(pair, RX, 30)
        require(pair.factory.read(LAST, "I") == (30,) and
                pair.factory.read(link + field("RadioLink.tx"), "II") == (0, 0),
                "DUT completion without data")
        calls, covered = pair.results()
        counts += calls
        reached.update(covered)

    # A control packet has already completed when the slave synchronizes.
    # Replacing the DMA header at that point must leave this packet intact.
    for bank in (0, 1):
        pair, link, frame, _ = setup_test(elf, app, 0)
        header = frame + field("RadioFrame.rx_header_low") + 2*bank
        for cpu in pair.both:
            cpu.write(link + field("RadioLink.link_flags"), "B", 8)
            cpu.write(link + field("RadioLink.mode_flags"), "B", 1)

            def advance(address, width, write, value, cpu=cpu):
                if address == RX_WINDOW and not write:
                    cpu.write(header, "H", 0)
                return cpu.mmio(address, width, write, value)

            cpu.cpu.set_mmio(advance)
        receive(pair, frame, GOOD | 3, 10, bank=bank, header=(4 << 3) | 3)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            require(cpu.read(header, "H") == (0,), "Next DUT header published")
            packet, = cpu.read(link + field("RadioLink.received.next"), "I")
            require(packet != link + field("RadioLink.received") and
                    cpu.read(packet + field("ReceivePacket.length"), "HB") == (4, 3) and
                    cpu.load(packet + field("ReceivePacket.data"), 4) == bytes(range(4)),
                    "Completed DUT packet lost")
        counts += pair.counts
        reached.update(pair.factory.coverage())

    # The header carries ten bits of payload length. Cross the byte
    # boundary and reach the DH5 and 3-DH5 limits on opposite DMA banks.
    for bank, kind, length in ((1, 15, 256), (0, 47, 257), (0, 15, 339), (1, 47, 1021)):
        pair, link, frame, _ = setup_test(elf, app, 5, packet_type=kind)
        payload = bytes((7*i + (i >> 8)) & 255 for i in range(length))
        for cpu in pair.both:
            buffer, = cpu.read(link + field("RadioLink.rx_buffer[0]")+4*bank, "I")
            cpu.store(buffer, payload)
        receive(pair, frame, GOOD | (kind & 15), 27, bank=bank, header=length << 3 | 2)
        for cpu in pair.both:
            packet, = cpu.read(link + field("RadioLink.tx[0]")+4*bank, "I")
            require(packet and
                    cpu.read(packet + field("TransmitPacket.length"), "HH") == (length, length) and
                    cpu.read(frame + field("RadioFrame.tx_header[0]")+2*bank, "H") ==
                    (length << 3 | 6,) and
                    cpu.load(packet + field("TransmitPacket.data"), length) == payload,
                    "DUT loopback length and contents")
        counts += pair.counts
        reached.update(pair.factory.coverage())

    # Damaged DM1 data can refresh supervision in an active test, but
    # must never be delivered to the controller as a valid LMP packet.
    for bank in (0, 1):
        pair, link, frame, _ = setup_test(elf, app, 5)
        receive(pair, frame, 0x9203, 23, bank=bank, header=4 << 3 | 3)
        require(pair.factory.read(link + field("RadioLink.supervision_start"), "I") == (23,) and
                pair.factory.read(link + field("RadioLink.received"), "II") ==
                (link + field("RadioLink.received"), link + field("RadioLink.received")) and
                pair.factory.read(frame + field("RadioFrame.rx_control[0]")+bank, "B") == (0,),
                "DUT damaged control packet")
        counts += pair.counts
        reached.update(pair.factory.coverage())

    # At the first supervision clock read the other DMA bank changes
    # ownership and publishes a new header. Selection uses the initial
    # ready bits, but a selected packet uses the newly published length.
    for first, pending in product((0, 1), (0, 1)):
        pair, link, frame, _ = setup_test(elf, app, 0)
        other = first ^ 1
        previous, current = (4 << 3) | 3, (11 << 3) | 3
        header = frame + field("RadioFrame.rx_header_low")+2*other
        for cpu in pair.both:
            cpu.write(frame + field("RadioFrame.rx_toggle"), "BB", first, other)
            cpu.write(frame + field("RadioFrame.rx_status[0]"), "4H",
                      GOOD | 3, GOOD | 3, previous, previous)
            cpu.write(frame + field("RadioFrame.rx_clock_low"), "I", 30)
            cpu.write(frame + field("RadioFrame.rx_control[0]")+first, "B", 0x81)
            cpu.write(frame + field("RadioFrame.rx_control[0]")+other, "B", 0xFE | pending)

            def publish(address, width, write, value, cpu=cpu):
                if address == CLOCK and not write and cpu.read(header, "H") == (previous,):
                    cpu.write(frame + field("RadioFrame.rx_control[0]")+other, "B", 0xFF ^ pending)
                    cpu.write(header, "H", current)
                return cpu.mmio(address, width, write, value)

            cpu.cpu.set_mmio(publish)
        fire(pair, RX, 30)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            require(cpu.read(frame + field("RadioFrame.rx_control[0]")+first, "B") == (0x80,) and
                    cpu.read(frame + field("RadioFrame.rx_control[0]")+other, "B") ==
                    (0xFF ^ pending,), "Preserve DMA bank flags")
            head, tail = cpu.read(link + field("RadioLink.received"), "II")
            lengths = tuple(cpu.read(item + field("ReceivePacket.length"), "H")[0]
                            for item in (head, tail))
            require((head != tail) == bool(pending) and lengths == (4, 11 if pending else 4),
                    "DUT selects pending banks and samples each packet header in turn")
        calls, covered = pair.results()
        counts += calls
        reached.update(covered)

    # The rearm decision persists for the rest of this interrupt. A
    # control packet on bank zero reopens itself but suppresses automatic
    # rearming of bank one if that data packet is processed second.
    # A second control packet must still be queued and rearm itself.
    for first, kind in product((0, 1), (2, 3)):
        pair, link, frame, _ = setup_test(elf, app, 0)
        for cpu in pair.both:
            cpu.write(frame + field("RadioFrame.rx_toggle"), "BB", first, first ^ 1)
            cpu.write(frame + field("RadioFrame.rx_status[0]"), "4H",
                      GOOD | 3, GOOD | 3, (4 << 3) | 3, (7 << 3) | kind)
            cpu.write(frame + field("RadioFrame.rx_clock_low"), "I", 30)
            cpu.write(frame + field("RadioFrame.rx_control"), "BB", 1, 1)
        fire(pair, RX, 30)
        require(pair.factory.read(frame + field("RadioFrame.rx_control"), "BB") ==
                (0, int(first == 0 and kind == 2)),
                "DUT rearm order")
        if kind == 3:
            head, tail = pair.factory.read(link + field("RadioLink.received"), "II")
            lengths = tuple(pair.factory.read(item + field("ReceivePacket.length"), "H")[0]
                            for item in (head, tail))
            require(lengths == ((4, 7) if not first else (7, 4)), "DUT control queue order")
        counts += pair.counts
        reached.update(pair.factory.coverage())

    # A pause or exit request can replace the scenario while the previous
    # loopback session is still marked active. Drain the incoming packet
    # without allocating a reply for either state.
    for scenario, bank in product((0, 255), (0, 1)):
        pair, link, frame, test = setup_test(elf, app, 5)
        for cpu in pair.both:
            require(cpu.read(test + field("TestMode.started"), "B") == (1,), "DUT loopback active")
            cpu.write(test, "B", scenario)
        receive(pair, frame, GOOD | 3, 31, bank=bank, header=(7 << 3) | 2)
        require(pair.factory.read(link + field("RadioLink.tx"), "II") == (0, 0) and
                pair.factory.read(link + field("RadioLink.user"), "II") ==
                (link + field("RadioLink.user"), link + field("RadioLink.user")),
                "Inactive DUT scenario queued a reply")
        counts += pair.counts
        reached.update(pair.factory.coverage())

    # Hardware generation (scenario 4) is covered by observe_test_descriptor.
    patterns = {1: 0, 2: 1, 3: 0xaa, 9: 0x0f}
    for scenario in range(10):
        pair, link, frame, _ = setup_test(elf, app, scenario)
        for i, status in enumerate((0, 0x8200, 0x9203, GOOD, GOOD | 3, GOOD | 4, GOOD | 14)):
            for cpu in pair.both:
                cpu.write(frame + field("RadioFrame.tx_control"), "BB", 1, 1)
                cpu.write(link + field("RadioLink.link_flags"), "B", 8 if i & 1 else 0)
                cpu.write(link + field("RadioLink.mode_flags"), "B", 1)
            previous, = pair.factory.read(link + field("RadioLink.supervision_start"), "I")
            receive(pair, frame, status, i+1, bank=i & 1, header=(32 << 3) | 2)
            # A sync indication alone refreshes supervision even in
            # pause. A damaged payload does so only during an active test.
            refresh = status != 0 and (status != 0x9203 or scenario != 0)
            require(pair.factory.read(link + field("RadioLink.supervision_start"), "I") ==
                    (i+1 if refresh else previous,),
                    f"DUT supervision scenario {scenario} status {status:#06x}")
            if scenario in patterns:
                expected = bytes([patterns[scenario]]) * 7
                for packet in pair.factory.read(link + field("RadioLink.tx"), "II"):
                    require(packet and
                            pair.factory.read(packet + field("TransmitPacket.length"), "HH") ==
                            (7, 7) and
                            pair.factory.load(packet + field("TransmitPacket.data"), 7) == expected,
                            f"DUT payload for scenario {scenario}")
            if status == GOOD | 4 and scenario in (5, 6, 7, 8):
                packet, = pair.factory.read(link + field("RadioLink.tx[1]"), "I")
                require(packet and
                        pair.factory.load(packet + field("TransmitPacket.data"), 27) ==
                        bytes(range(27)),
                        "Test echo truncated to packet limit")
        receive(pair, frame, GOOD | 3, 10, header=35)
        require(pair.factory.read(link + field("RadioLink.received.next"), "I") !=
                (link + field("RadioLink.received"),), "Test control packet")
        counts += pair.counts
        reached.update(pair.factory.coverage())
    return counts, reached


def queue_test_control(pair, link):
    packet = pair.call("transmit_alloc", 4, result=True)
    for cpu in pair.both:
        cpu.write(packet, "8BHH", 0, 0, 0, 0, 0, 0, 3, 3, 4, 0)
        cpu.store(packet + field("TransmitPacket.data"), bytes((254, 1, 0, 11)))
    pair.call("radio_enqueue", link, packet)
    return packet


def test_test_control(elf, app):
    counts, reached = Counter(), set()
    # Keep one TX bank busy. The control packet must mark that other
    # bank empty, even when the hardware toggle points to it first.
    for bank, toggle in product((0, 1), repeat=2):
        pair, link, frame, _ = setup_test(elf, app, 0)
        packet = queue_test_control(pair, link)
        for cpu in pair.both:
            cpu.write(frame + field("RadioFrame.link_control[0]"), "4H", 0x4024, 0x4024, 0, 0)
            cpu.write(frame + field("RadioFrame.tx_control"), "BB", 1-bank, bank)
        receive(pair, frame, GOOD, 10, bank=toggle)
        require(pair.factory.read(link + field("RadioLink.tx[0]")+4*bank, "I") == (packet,),
                "DUT selected TX bank")
        require(pair.factory.read(frame + field("RadioFrame.tx_control"), "BB") == (bank, 1-bank),
                "DUT opposite bank empty")
        counts += pair.counts
        reached.update(pair.factory.coverage())

    # Changes to the test pattern use the frame that supplied the bank
    # flags. Each packet is then submitted to the current link frame.
    for bank in (0, 1):
        pair, link, frame, _ = setup_test(elf, app, 0)
        active = pair.call("radio_frame_alloc", result=True)
        require(active and active != frame, "Second DUT transmit frame")
        for _ in range(2):
            queue_test_control(pair, link)
        for cpu in pair.both:
            for descriptor in (frame, active):
                cpu.write(descriptor + field("RadioFrame.link_control[0]"), "4H",
                          0x4024, 0x4024, 0, 0)
                cpu.write(descriptor + field("RadioFrame.tx_control"), "BB", 1, 1)

            def select(address, width, write, value, cpu=cpu):
                if address == TEST_PATTERN and write:
                    cpu.write(link + field("RadioLink.frame"), "I", active)
                return cpu.mmio(address, width, write, value)

            cpu.cpu.set_mmio(select)
        receive(pair, frame, GOOD, 10, bank=bank)
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            require(cpu.read(frame + field("RadioFrame.link_control[0]"), "4H") ==
                    (0x4004, 0x4004, 0, 0) and
                    cpu.read(frame + field("RadioFrame.tx_control"), "BB") == (1, 1),
                    "DUT pattern frame")
            require(cpu.read(active + field("RadioFrame.link_control[0]"), "4H") ==
                    (0x4023, 0x4023, 39, 39) and
                    cpu.read(active + field("RadioFrame.tx_control"), "BB") == (0, 0),
                    "DUT packets submitted")
        counts += pair.counts
        reached.update(pair.factory.coverage())

    completions = ((0, False), (4, False), (7, False), (255, False), (255, True))
    for (scenario, both), bank in product(completions, (0, 1)):
        pair, link, frame, test = setup_test(elf, app, 0, DiscoveryPort)
        packet = pair.call("transmit_alloc", 4, result=True)
        for cpu in pair.both:
            cpu.write(packet, "8BHH", 7, 4, 10, 6, 0, 3, 3, 3, 4, 0)
            cpu.store(packet + field("TransmitPacket.data"), bytes((254, 1, 0, 11)))
            cpu.write(test, "B", scenario)
            cpu.write(link + field("RadioLink.power_control.flags"), "B", 4)
        pair.call("radio_enqueue", link, packet)
        receive(pair, frame, GOOD, 10, bank=bank)
        require(pair.factory.read(link + field("RadioLink.tx[0]")+4*bank, "I") == (packet,),
                "DUT control descriptor")
        for cpu in pair.both:
            cpu.write(frame + field("RadioFrame.tx_control[0]")+bank, "B", 1)
        ram = pair.factory.ram_order
        before = ram.reads if ram else 0
        if both:
            # First finish TEST_OFF, then process a sync-only packet
            # in the other RX bank during the same interrupt.
            for cpu in pair.both:
                cpu.write(frame + field("RadioFrame.rx_toggle"), "BB", bank, bank)
                cpu.write(frame + field("RadioFrame.rx_status[0]")+2*bank, "H", GOOD)
                cpu.write(frame + field("RadioFrame.rx_status[0]")+2*(bank ^ 1), "H", 0x0200)
                cpu.write(frame + field("RadioFrame.rx_header"), "HH", 0, 0)
                cpu.write(frame + field("RadioFrame.rx_clock_low"), "I", 11)
                cpu.write(frame + field("RadioFrame.rx_control"), "BB", 1, 1)
            fire(pair, RX, 11)
        else:
            receive(pair, frame, GOOD, 11, bank=bank)
        if ram:
            # After TEST_OFF both TX banks poll started at physical
            # address 10 on each pass. A sync-only RX checks it too.
            expected = 2 if scenario == 255 else 0
            if both:
                expected += 3
            require(ram.reads - before == expected,
                    "DUT status reads after test completion")
        require(pair.factory.read(link + field("RadioLink.power_control.flags"), "B")[0] & 4 == 0,
                "Test power request completed")
        if scenario == 255:
            require(pair.factory.read(link + field("RadioLink.test"), "I") == (0,),
                    "Test context released")
            require(event(pair) == b"\xfa\x01\x00", "Test completion event")
        counts += pair.counts
        reached.update(pair.factory.coverage())
    return counts, reached
