"""HCI reset with pending scans, page completion and shared radio resources."""

from addresses import at, field, size
from board import controller
from context import JIFFIES
from machine import require
from test_diff_activity import HEAD, TIMER, CURRENT, bind, define, watch_idle
from test_diff_classic_clock import CLOCK, fire
from test_diff_classic_start import ControllerPort, STATE, start
from test_diff_exchange import ALLOCATED, BASE, EXCHANGE, FLAGS
from test_diff_le import RadioPair, list_entries, variables
from timers import NORMAL, READY, TIMER_RAM, USER, TaskTimers, timers

DATA, DESCRIPTOR = 0x18300, 0x18400
INFO, REQUEST, CONNECTIONS = at("hci_info"), at("page_request"), at("connections")
HOST, POOL = 0x18600, 0x18700
PEER = bytes.fromhex("123456789abc")
PAGE, PAGE_SCAN = at("page"), at("page_scan")
INQUIRY, INQUIRY_SCAN, SEARCH = at("inquiry"), at("inquiry_scan"), at("random_page")
EIR, RX_EIR, PATTERN, ALARM = 0x1C00C0, 0x1C00C4, 0x1C00D0, 0x1C00E4
RANDOM, RSSI = 0x1E3B00, 0x1CFD8C


class DiscoveryPort(ControllerPort):
    # Watch the word containing the DUT status byte at address 10
    # after the controller has cleared its test context.
    ordered_windows = ((8, 4),)

    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update({EIR: 0, RX_EIR: 0, ALARM: 0, RANDOM: 0, PATTERN: 0, RSSI: 0})

    def mmio(self, address, width, write, value):
        if address not in (EIR, RX_EIR, ALARM, RANDOM, PATTERN, RSSI):
            return super().mmio(address, width, write, value)
        if address in (EIR, ALARM):
            require(write, "Write discovery configuration")
        if address in (RANDOM, RSSI):
            require(not write, "Read radio sample")
        require(width == 4, "Discovery register width")
        if write:
            self.regs[address] = value
        else:
            value = self.regs[address]
        self.accesses.append((address, write, value))
        return value


class DiscoveryPair(RadioPair):
    timer_callbacks = {at(name): name for name in (
        "begin_page_scan", "begin_inquiry_scan", "begin_page", "lmp_connection_timeout",
        "lmp_encryption_timeout")}

    # The controller can replace one request with another in the middle
    # of a single IRQ. Check the callbacks in both copies, even after free.
    activities = {
        PAGE: (field("Page.activity"), "page_ops"),
        PAGE_SCAN: (field("PageScan.activity"), "page_scan_ops"),
        INQUIRY_SCAN: (field("InquiryScan.activity"), "inquiry_scan_ops"),
        INQUIRY: (field("Inquiry.activity"), "inquiry_ops"),
        SEARCH: (field("RandomPage.activity"), "search_ops"),
    }

    def bind_request(self, owner, request):
        activity, symbol = self.activities[owner]
        self.bind_heap_pointer(request + activity + field("RadioActivity.ops"), symbol)
        if owner == INQUIRY:
            self.bind_heap_pointer(request + field("Inquiry.complete"), "inquiry_complete")
        elif owner == PAGE:
            self.bind_heap_pointer(request + field("Page.complete"), "lmp_page_complete")

    def check(self, name):
        if self.relocated:
            for owner in self.activities:
                request, = self.factory.read(owner, "I")
                if request:
                    self.bind_request(owner, request)
            for entry in list_entries(self.factory, HEAD):
                # Connection activities belong to heap-allocated ACL links.
                activity = entry - field("RadioActivity.entry")
                if self.factory.read(activity + field("RadioActivity.kind"), "H") == (32,):
                    self.bind_heap_pointer(activity + field("RadioActivity.ops"), "connection_ops")
        super().check(name)


def setup(elf, app, port=DiscoveryPort):
    pair = start(elf, app, port, pair_type=DiscoveryPair)
    watch_idle(pair)
    for slot in (CONNECTIONS, at("connections", "[1]")):
        pair.bind_pointer(slot + field("LmpConnection.role_handler"), "lmp_query_name")
    pair.windows += (*TIMER_RAM, *variables("classic_device", "hci_info", "page_request",
                                            "pending_page_scan", "pending_inquiry_scan"),
                     (HOST, 1280), (READY, 80), (controller("host"), 4))
    pair.call("buffer_init", POOL, 1024, result=True)
    pair.call("semaphore_create", READY, 0)
    for cpu in pair.both:
        cpu.write(controller("host"), "I", HOST)
        cpu.write(HOST, "III", POOL, POOL, 1)
        cpu.store(DATA, PEER)
        bind(cpu)
    return pair


def command(pair, opcode, data=b""):
    packet = opcode.to_bytes(2, "little") + bytes([len(data)]) + data
    for cpu in pair.both:
        cpu.store(DATA+32, packet)
    pair.call("controller_receive", 1, DATA+32, len(packet))
    pair.call("task_wait", DESCRIPTOR, result=True)
    pair.call("workers_run", at("controller_workers"), budget=100000)


def event(pair):
    item = pair.call("buffer_pop", POOL, result=True)
    if not item:
        return None
    length, = pair.factory.read(item, "B")
    result = pair.factory.load(item+1, length)
    pair.call("buffer_release", item)
    return result


def intervals(pair):
    # A cancellation remains linked until the timer task runs.
    entries = (pair.factory.read(timer + field("Timer.interval"), "I")[0]
               for timer in timers(pair.factory, NORMAL))
    return sorted(word & 0xffffff for word in entries if not word & (1 << 24))


def test_discovery(elf, app):
    pair = setup(elf, app)
    # The primary vendor handler consumes FCC before Classic dispatch.
    # Both entries acknowledge it even when no test link is active.
    fcc = bytes((1, 37, 2, 0, 0xff, 0))
    complete = bytes.fromhex("0e 04 01 01fc 00")
    for cpu in pair.both:
        cpu.write(at("baseband", "test_link"), "I", 0)
    command(pair, 0xfc01, fcc)
    require(event(pair) == complete and not event(pair), "FCC without an active link")
    for opcode, parameters in ((0xfc01, fcc), (0xfc02, PEER + bytes(4))):
        for cpu in pair.both:
            cpu.store(DATA+64, parameters)
        handled = pair.call("classic_vendor_command", opcode, DATA+64, result=True)
        require(handled == (opcode == 0xfc01), "Classic vendor handler accepts only FCC")
        require(event(pair) == (complete if handled else None) and not event(pair),
                "Classic vendor completion")
    for mask in (1, 2, 3, 3, 7, 4, 0, 255, 0):
        pair.call("lmp_scan_enable", mask, budget=50000)
        require(intervals(pair) == [d for bit, d in ((1, 10), (2, 300)) if bit & mask],
                "Scan delays")
    # Replacing an outstanding connection with a name lookup cancels the
    # old page before publishing the new peer and its setup timer.
    other = PEER[::-1]
    for cpu in pair.both:
        cpu.store(DATA+32, other)
    pair.call("lmp_page", 0, DATA, 2, 0x8421)
    pair.call("lmp_page", 1, DATA+32, 1, 0x1234, budget=50000)
    require(event(pair) == bytes.fromhex("03 0b fd 0000") + PEER + b"\x01\0",
            "Previous page cancelled")
    require(pair.factory.read(REQUEST, "6sBBI") == (other, 1, 1, 0x1234) and
            intervals(pair) == [20], "Only the replacement page remains active")
    pair.call("lmp_cancel_page", budget=50000)
    require(not event(pair) and not intervals(pair), "Quietly cancel replacement lookup")

    for name in (0, 1):
        pair.call("lmp_page", name, DATA, 2, 0x8421)
        require(pair.call("lmp_name_pending", result=True) == name, "Name request")
        require(intervals(pair) == [20], "Page delay")
        pair.call("lmp_cancel_page", budget=50000)
        expected = bytes.fromhex("03 0b fd 0000") + PEER + b"\x01\0"
        require(event(pair) == (None if name else expected), "Cancelled page")
        for reason in (-22, -35, 0):
            for cpu in pair.both:
                cpu.write(at("page_request", "name_request"), "B", name)
            pair.call("lmp_page_complete", DATA, reason, budget=50000)
            reply = event(pair)
            if name:
                expected = b"\x07\x07\x04" + PEER if reason == -35 else None
            elif reason:
                status = 4 if reason == -35 else 253
                expected = bytes([3, 11, status, 0, 0]) + PEER + b"\x01\0"
            else:
                expected = None
            require(reply == expected, f"Page completion {name} {reason}: {reply}")
    for cpu in pair.both:
        cpu.write(at("connections", "[0].state"), "I", 8)
    for name in ("begin_page", "begin_inquiry_scan", "begin_page_scan"):
        pair.call(name, 0)
    require(intervals(pair) == [50]*3, "Retry on pending detach")
    pair.call("classic_reset", budget=100000)
    require(not intervals(pair), "Reset cancels retries")
    return pair.results()


def test_reset(elf, app):
    from test_diff_radio_link import open_link

    pair = setup(elf, app)
    for kind, ptr, record in ((16, PAGE, "Page"), (2, INQUIRY_SCAN, "InquiryScan"),
                              (4, PAGE_SCAN, "PageScan")):
        item = pair.call("bt_malloc", size(record), result=True)
        activity = field(f"{record}.activity")
        frame = pair.call("radio_frame_alloc", result=True)
        require(item and frame, "Discovery resources")
        for cpu in pair.both:
            cpu.write(ptr, "I", item)
            cpu.write(item + field(f"{record}.frame"), "I", frame)
            define(cpu, item+activity, 1, kind)
            if kind == 16:
                cpu.write(item + field("Page.lt_address"), "B", 3)
                cpu.store(item + field("Page.remote.peer.address"), PEER)
                cpu.write(item + field("Page.complete"), "I", cpu.at("lmp_page_complete"))
        pair.call("activity_add", item+activity)
    pair.call("timer_user_start")
    timer, = timers(pair.factory, USER)
    timer_id, = pair.factory.read(timer + field("Timer.id"), "H")
    for cpu in pair.both:
        cpu.write(at("baseband", "addresses"), "BBH", 8, 45, timer_id)
    command(pair, 0x0c03)
    require(event(pair) == bytes.fromhex("03 0b fd 0000") + PEER + b"\x01\0", "Page event")
    require(event(pair) == bytes.fromhex("0e 04 01 03 0c 00"), "HCI Reset complete")
    require(not event(pair), "No extra HCI events")
    require(pair.factory.read(ALLOCATED, "B") == (0,), "All frames released")
    require(pair.factory.read(TIMER, "B") == (255,), "Rotation stopped")
    require(pair.factory.read(CURRENT, "I") == (0,), "Activities stopped")
    pair.call("timer_high_dispatch")
    require(not list(timers(pair.factory, USER)), "Supervision stopped")
    command(pair, 0x0c03)
    require(event(pair) == bytes.fromhex("0e 04 01 03 0c 00"), "Repeated HCI Reset")

    # The public close operation may run twice before the timer task
    # processes the first cancellation.
    pair.call("timer_user_start")
    timer, = timers(pair.factory, USER)
    timer_id, = pair.factory.read(timer + field("Timer.id"), "H")
    for cpu in pair.both:
        cpu.write(at("baseband", "supervision_timer"), "H", timer_id)
    for _ in range(2):
        pair.call("classic_cancel_supervision")
        require(pair.factory.read(at("baseband", "supervision_timer"), "H") == (0,),
                "Supervision handle cleared")
    pair.call("timer_high_dispatch")
    require(not list(timers(pair.factory, USER)), "No pending supervision callback")

    # A live TWS peer is exempt from the ACL guard, but its activity
    # and connection record still participate in a controller reset.
    peer = open_link(pair, 1, 1)
    for cpu in pair.both:
        cpu.write(peer + field("RadioLink.link_flags"), "B", (1 << 3) | (1 << 2))
        cpu.write(at("connections", "[1].handle"), "H", 8)
        cpu.write(at("connections", "[1].link"), "I", peer)
    pair.call("classic_reset", budget=100000)
    require(pair.factory.load(CONNECTIONS, size("connections")) ==
            bytes(size("connections")), "Reset drops the TWS handle")
    require(pair.factory.read(CURRENT, "I") == (0,), "TWS activity stopped")
    return pair.results()


def deliver(pair, now):
    # Post due timers from the timer task, then let the controller's own
    # mailbox loop handle callbacks until it consumes the sentinel.
    for cpu in pair.both:
        cpu.write(JIFFIES, "I", now)
    waits = [TaskTimers.process(cpu) for cpu in pair.both]
    require(waits[0] == waits[1], "Timer wait")
    pair.bind_messages()
    pair.check("Discovery timer dispatch")
    pair.call("task_post", pair.address("controller_name"),
              0x400008, 0, 0, result=True)
    pair.call("task_wait", DESCRIPTOR, result=True, budget=100000)
    require(pair.factory.read(DESCRIPTOR, "I") == (0x400008,), "Controller mailbox drained")
    return waits[0]


def switch_scan_buffer(pair):
    # The FHS transfer starts on one scan. During the first RX pointer
    # update a new scan takes ownership of the second receive bank.
    replacement = pair.call("bt_malloc", size("PageScan"), result=True)
    previous = []
    for cpu in pair.both:
        samples = []

        def switch(address, width, write, value, cpu=cpu, samples=samples):
            if address == BASE and not write:
                scan, = cpu.read(PAGE_SCAN, "I")
                if scan:
                    samples.append(scan)
                    if len(samples) == 3:
                        previous.append(scan)
                        cpu.write(PAGE_SCAN, "I", replacement)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    pair.call("radio_start_page_scan")
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    require(len(previous) == 2 and previous[0] == previous[1], "Both initial scan owners agree")
    frame, = pair.factory.read(replacement + field("PageScan.frame"), "I")
    old = previous[0] + field("PageScan.fhs")-EXCHANGE
    require(pair.factory.read(frame + field("RadioFrame.lmp_rx_pointer"), "HH") == (old, old),
            "LMP offsets share one FHS buffer")
    require(pair.factory.read(frame + field("RadioFrame.rx_pointer"), "HH") ==
            (old, replacement + field("PageScan.fhs")-EXCHANGE),
            "Bank one resamples the page scan")


def check_scan_resources(pair):
    # All four requests reserve a frame before taking a block from the
    # 3 KiB TX pool. Even the smallest request needs more than 112 bytes.
    busy = pair.call("bt_malloc", 2960, result=True)
    require(busy, "Reserve discovery buffers")
    requests = ((PAGE, "radio_start_page", (0, 0)),
                (PAGE_SCAN, "radio_start_page_scan", ()),
                (INQUIRY, "radio_start_inquiry", (DATA, 1280, 1)),
                (INQUIRY_SCAN, "radio_start_inquiry_scan", (25,)))
    for owner, name, args in requests:
        for cpu in pair.both:
            cpu.reads[CLOCK] = list(range(100, 110))
        pair.call(name, *args, budget=50000)
        for cpu in pair.both:
            require(cpu.read(owner, "I") == (0,), f"{name} published a partial request")
            require(cpu.read(ALLOCATED, "B") == (0,), f"{name} leaked a frame")
            cpu.reads.clear()
    pair.call("bt_free", busy)


def test_scan(elf, app):
    pair = setup(elf, app)
    check_scan_resources(pair)
    # Keep the response separate from the mailbox inbox. The inbox
    # receives the timer callback before the inquiry scan copies the EIR.
    response = 0x18500
    payload = bytes(range(128))
    for mask, length in ((3, 0), (2, 12), (1, 16), (3, 17), (1, 128)):
        for cpu in pair.both:
            cpu.write(JIFFIES, "I", 0)
            cpu.regs[CLOCK] = 100
            cpu.store(at("hci_info", "address"), PEER)
            cpu.store(response, payload)
            cpu.write(at("classic_device", "response"), "4BI", mask & 1, length != 16, length,
                      3 if length <= 16 else 10, response)
        pair.call("lmp_scan_enable", mask)
        deliver(pair, 1)
        scan, = pair.factory.read(INQUIRY_SCAN, "I")
        require(bool(scan) == bool(mask & 1), "Inquiry delay")
        if scan:
            for cpu in pair.both:
                require(cpu.load(scan + field("InquiryScan.eir"), length) == payload[:length],
                        "Inquiry response bytes")
        require(pair.factory.read(PAGE_SCAN, "I") == (0,), "Early page scan")
        deliver(pair, 30)
        require(bool(pair.factory.read(PAGE_SCAN, "I")[0]) == bool(mask & 2), "Page scan delay")
        for ptr, name in ((INQUIRY_SCAN, "radio_start_inquiry_scan"),
                          (PAGE_SCAN, "radio_start_page_scan")):
            if pair.factory.read(ptr, "I")[0]:
                pair.call(name, 0)
        for tick in range(8):
            fire(pair, 128 + 32*tick, 1)
        for cpu in pair.both:
            cpu.reads[CLOCK] = list(range(4096, 4106))
        pair.call("lmp_scan_enable", 0, budget=100000)
        require(pair.factory.read(ALLOCATED, "B") == (0,), "Scan frames")
        pair.call("classic_reset", budget=50000)
        for cpu in pair.both:
            cpu.reads.clear()
        fire(pair, 4200, 2)
        require(pair.factory.read(at("baseband", "timers_used"), "B") == (0,),
                "Final idle interrupt")
    switch_scan_buffer(pair)
    return pair.results()


def test_scan_pause(elf, app):
    pair = setup(elf, app)
    # Response metadata belongs to the payload already copied into the
    # inquiry buffer, even if a new EIR arrives while setting up DMA.
    for cpu in pair.both:
        cpu.store(DATA+160, bytes(range(16)))
        cpu.write(at("classic_device", "response"), "4BI", 1, 1, 16, 3, DATA+160)

        def update_eir(address, width, write, value, cpu=cpu):
            if address == BASE and not write and cpu.read(INQUIRY_SCAN, "I")[0]:
                cpu.write(at("classic_device", "response.length"), "BB", 8, 2)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(update_eir)
    pair.call("radio_start_inquiry_scan", 25)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    scan, = pair.factory.read(INQUIRY_SCAN, "I")
    frame, = pair.factory.read(scan + field("InquiryScan.frame"), "I")
    require(pair.factory.read(at("classic_device", "response.length"), "BB") == (8, 2),
            "EIR changed during DMA setup")
    require(pair.factory.regs[EIR] ==
            (16 << 20 | 3 << 16 | (scan + field("InquiryScan.eir")-EXCHANGE)),
            "Program the response already copied")
    header = (16 << 3) | 3
    require(pair.factory.read(frame + field("RadioFrame.tx_header"), "HH") == (header, header),
            "Both EIR bank lengths")
    for now in (0, 5, 33, 0x3ffffff, 0x4000001, 0x7ffffff):
        for delta in (-40, -33, -32, -31, -25, -24, -23, -1, 0, 1, 12):
            for cpu in pair.both:
                cpu.regs[CLOCK] = now
                cpu.write(scan, "BB", 2, 1)
                cpu.write(scan + field("InquiryScan.rx_clock"), "I", (now+delta) & 0x7ffffff)
            delay = pair.call("pause_inquiry_scan", scan + field("InquiryScan.activity"),
                              result=True)
            require(delay <= 8, "Inquiry stop guard")
            require(pair.call("pause_inquiry_scan", scan + field("InquiryScan.activity"),
                              result=True) == 0,
                    "Already suspended")
    pair.call("radio_start_page_scan")
    item, = pair.factory.read(PAGE_SCAN, "I")
    for value in (0, 1, 2, 3):
        for cpu in pair.both:
            cpu.regs[RANDOM] = value
            cpu.write(item + field("PageScan.random"), "B", 1)
            cpu.write(item + field("PageScan.count"), "B", 2)
            cpu.store(item + field("PageScan.address[1]"), PEER)
        pair.call("listen_for_page", item + field("PageScan.activity"), result=True)
        pair.call("pause_page_scan", item + field("PageScan.activity"), result=True)
        require(pair.factory.read(item + field("PageScan.activity.slots"), "H") ==
                (32 << (value & 1),), "Random scan window")
    switch_inquiry(pair, scan, item)
    counts, reached = pair.results()

    # A response below the exchange base has no 16-bit DMA offset.
    # Stop at the assertion before exposing an invalid EIR to the radio.
    from test_diff_radio_rx import expect_radio_assert
    pair = setup(elf, app)
    for cpu in pair.both:
        cpu.store(DATA+160, bytes(range(16)))
        cpu.write(at("classic_device", "response"), "4BI", 1, 1, 16, 3, DATA+160)
        cpu.regs[BASE] = 0x10000
    expect_radio_assert(pair, "radio_start_inquiry_scan", at("radio_start_inquiry_scan"), 25,
                        reason="invalid EIR offset")
    for cpu in pair.both:
        item, = cpu.read(INQUIRY_SCAN, "I")
        require(item and cpu.load(item + field("InquiryScan.eir"), 16) == bytes(range(16)),
                "Response copied before check")
        require(not any(addr == EIR for addr, *_ in cpu.accesses), "Invalid EIR reached the radio")
    calls, covered = pair.results()
    return counts + calls, reached | covered


def switch_inquiry(pair, scan, page_scan):
    # The clock latch can complete after a new scan has taken over. Stop
    # the old frame and report suspension to the new owner.
    pair.call("listen_for_inquiry", scan + field("InquiryScan.activity"), result=True)
    replacement = pair.call("bt_malloc", size("InquiryScan"), result=True)
    other, = pair.factory.read(page_scan + field("PageScan.frame"), "I")
    require(pair.factory.read(FLAGS, "B")[0] & 1, "Inquiry frame active")
    for cpu in pair.both:
        cpu.store(replacement, cpu.load(scan, size("InquiryScan")))
        cpu.write(replacement + field("InquiryScan.frame"), "I", other)

        def switch(address, width, write, value, cpu=cpu):
            if address == CLOCK and not write:
                cpu.write(INQUIRY_SCAN, "I", replacement)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    pair.call("pause_inquiry_scan", scan + field("InquiryScan.activity"), result=True)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    require(not pair.factory.read(FLAGS, "B")[0] & 1, "Suspend the original frame")
    require(pair.factory.read(replacement, "B") == (3,), "Report to the new inquiry owner")


def test_page(elf, app):
    pair = setup(elf, app)
    ops = pair.address("page_ops")
    pair.bind_pointer(ops.original, "send_page")
    pair.bind_pointer(ops.original+4, "pause_page")
    pair.windows += ((pair.address("train_repetitions"), size("train_repetitions")),
                     (ops, size("page_ops")))
    for repetition in range(3):
        for offset in (0, 1, 0x7fff, 0x8000, 0x8123, 0xffff):
            now = 0x7fffff0 if offset & 1 else 200
            for cpu in pair.both:
                cpu.write(JIFFIES, "I", 0)
                cpu.store(at("hci_info", "address"), PEER[::-1])
                cpu.write(at("classic_device", "device_class"), "I", 0x2508)
                cpu.regs[CLOCK] = now
            pair.call("lmp_page", 0, DATA, repetition, offset)
            require(deliver(pair, 1) == 1 and pair.factory.read(PAGE, "I") == (0,), "Early paging")
            require(deliver(pair, 2) == 0, "Page timer still pending")
            item, = pair.factory.read(PAGE, "I")
            require(item and pair.factory.read(CURRENT, "I") == (item + field("Page.activity"),),
                    "Outgoing activity")
            require(pair.factory.read(item + field("Page.train_limit"), "B") ==
                    ((1, 128, 0)[repetition],), "Train counter")
            require(pair.factory.read(item + field("Page.timeout"), "I") ==
                    ((now+12800) & 0x7ffffff,), "Page timeout")
            difference = (offset << 1) & 0xffff if offset & 0x8000 else 0
            require(pair.factory.read(item + field("Page.remote.peer.clock_offset"), "I") ==
                    (difference,), "Peer clock offset")
            require(pair.factory.load(item + field("Page.remote.peer.address"), 6) == PEER,
                    "Page address")
            require(pair.factory.regs[ALARM] == now+18, "Discovery alarm")
            pair.call("radio_start_page", 0, 0)
            for cpu in pair.both:
                cpu.regs[RANDOM] = offset
                cpu.write(item + field("Page.random"), "B", 1)
            pair.call("pause_page", item + field("Page.activity"), result=True)
            frame, = pair.factory.read(item + field("Page.frame"), "I")
            for cpu in pair.both:
                cpu.write(frame + field("RadioFrame.tx_toggle"), "B", offset & 1)
            pair.call("send_page", item + field("Page.activity"), result=True)
            for cpu in pair.both:
                cpu.reads[CLOCK] = list(range(1000, 1010))
            pair.call("lmp_cancel_page", budget=50000)
            require(pair.factory.read(at("baseband", "addresses"), "B") == (0,), "LT_ADDR released")
            require(event(pair) == bytes.fromhex("03 0b fd 0000") + PEER + b"\x01\0",
                    "Cancel active page")
            pair.call("radio_cancel_page")
            require(not event(pair), "No duplicate page cancellation")
            pair.call("classic_reset", budget=50000)
            for cpu in pair.both:
                cpu.reads.clear()
            fire(pair, 1100, 2)
    # Both link slots in use, then all three exchange frames reserved.
    first, second = 0x18C00, 0x18E00
    for cpu in pair.both:
        cpu.write(STATE, "II", first, second)
        cpu.write(first, "II", second, STATE)
        cpu.write(second, "II", STATE, first)
        for link in (first, second):
            cpu.write(link + field("RadioLink.frame"), "I", link+280)
    pair.call("radio_start_page", 0, 0)
    require(pair.factory.read(PAGE, "I") == (0,), "No free link")
    for cpu in pair.both:
        cpu.write(STATE, "II", STATE, STATE)
        cpu.write(ALLOCATED, "B", 7)
    pair.call("radio_start_page", 0, 0)
    require(pair.factory.read(PAGE, "I") == (0,), "No free frame")

    # One list entry is still linked after releasing its frame. This
    # entry must not prevent a page alongside the other active link.
    for cpu in pair.both:
        cpu.write(STATE, "II", first, second)
        cpu.write(second + field("RadioLink.frame"), "I", 0)
    # The host can change its page timeout while the radio is setting
    # up FHS receive DMA. Only the next request sees that change.
    for cpu in pair.both:
        cpu.write(ALLOCATED, "B", 0)
        cpu.write(at("classic_device", "page_timeout"), "H", 2000)
        cpu.regs[CLOCK] = 100

        def change_timeout(address, width, write, value, cpu=cpu):
            if address == BASE and not write and cpu.read(PAGE, "I")[0]:
                cpu.write(at("classic_device", "page_timeout"), "H", 750)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(change_timeout)
    pair.call("radio_start_page", 0, 0)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    item, = pair.factory.read(PAGE, "I")
    require(item and pair.factory.read(at("classic_device", "page_timeout"), "H") == (750,),
            "Timeout updated during paging")
    require(pair.factory.read(item + field("Page.timeout"), "I") == (3300,),
            "Use the original page timeout")
    switch_page(pair, item)
    return pair.results()


def switch_page(pair, item):
    # The outgoing FHS address is latched before DMA. The train, gain
    # index and active state use the owner current after that transfer.
    replacement = pair.call("bt_malloc", size("Page"), result=True)
    frame, = pair.factory.read(item + field("Page.frame"), "I")
    bank = pair.factory.read(frame + field("RadioFrame.tx_toggle"), "B")[0] & 1
    for cpu in pair.both:
        cpu.write(item + field("Page.train"), "B", 0)
        cpu.store(replacement, cpu.load(item, size("Page")))
        cpu.write(replacement, "B", 3)
        cpu.write(replacement + field("Page.state"), "B", 3)
        cpu.write(replacement + field("Page.train"), "B", 1)

        def switch(address, width, write, value, cpu=cpu):
            if address == BASE and not write:
                cpu.write(PAGE, "I", replacement)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    pair.call("send_page", item + field("Page.activity"), result=True)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    require(pair.factory.read(frame + field("RadioFrame.tx_pointer") + 2*bank, "H") ==
            (item + field("Page.fhs")-EXCHANGE,), "Original FHS")
    require(pair.factory.read(frame + field("RadioFrame.format"), "B")[0] & 128, "New page train")
    require(pair.factory.read(replacement, "B") == (4,), "Advance the current gain index")
    require(pair.factory.read(replacement + field("Page.state"), "B") == (2,),
            "Activate the current page")
