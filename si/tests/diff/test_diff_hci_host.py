"""Follow a peripheral connection through the booted controller and host tasks.

The port supplies completed DMA descriptors and raises IRQ 38 at user-task
boundaries. This checks the firmware's processing of received bytes and
transmit completions, without modelling RF propagation or on-air timing.
"""

from collections import Counter
from struct import pack

from addresses import at, field, size
from board import controller, packet as board_packet
from bus import DMA_IRQ, PENDING, SPI
from hid_peer import discover_hid
from host_radio import ATT, TX, Peripheral, direct_report, input_notification, main_sample
from kernel import RUNNING
from le_callbacks import CALLBACKS, check_tables
from loop_io import becomes
from machine import require
from pointers import moved_pointers
from stack_trace import StackPair
from switch_burst import guard_failure, pending_during_switch
from test_diff_dongle import boot_pointers, compare_state
from test_diff_le import EXCHANGE, RADIOS, SLOTS, le_radio, list_entries
from test_diff_le_adv import PEER
from test_diff_le_packet import VERSION
from test_diff_le_rx import receive_buffer
from test_diff_reset import load_image


HOST_ACL = 0x400002
MOTORS = at("board", "left")
NAME = field("Task.name")
HANDLE = field("LeLink.handle")
OUTSTANDING = field("LeLink.outstanding")
FRAGMENTS = field("LeTransfer.fragments")
TX_LIMIT, RX_LIMIT = field("LeLink.length.tx"), field("LeLink.length.rx")


class MotorTransfer(Peripheral):
    """Request Main SPI completion between the host's two motor writes."""

    publication = None
    acl_step = 0
    deferred = None

    def arm(self, request, levels):
        self.begin_request(request)
        old = self.load(MOTORS, 2)
        require(old[0] != levels[0] and old[1] != levels[1], "Both motors must change")
        self.publication = old, levels
        self.start_step = self.cpu.steps

    def run(self, count):
        cpu = self.cpu
        if self.deferred:
            entries, new = self.deferred
            steps = super().run(1)
            if cpu.get_reg("irq_entries") == entries:
                return steps
            cpu.irq_line(DMA_IRQ, 0)
            require(cpu.get_reg("irq_entries") == entries+1 and cpu.get_reg("icfg") == 0x208,
                    "Priority 3 DMA IRQ")
            require(self.load(MOTORS, 2) == new, "Both motor writes before the SPI IRQ")
            self.deferred = None
            return steps
        if not self.publication or self.acl_step < self.start_step:
            return super().run(count)
        old, new = self.publication
        levels = self.load(MOTORS, 2)
        if levels == old:
            return super().run(1)
        task, = self.read(RUNNING, "I")
        require(self.load(task+NAME, 8) == b"btstack\0" and levels == new[:1]+old[1:],
                "Host publishes left before right")
        self.publication = None

        # The interrupt has to wait for the right motor.
        self.write_step = cpu.steps-self.start_step
        self.regs[SPI] |= PENDING
        cpu.irq_line(DMA_IRQ, 1)
        self.deferred = cpu.get_reg("irq_entries"), new
        return self.run(1)

    def finish(self):
        require(self.publication is None and self.deferred is None, "Pending motor update")
        return self.finish_reply()


def motor_boundary(cpu, address, data):
    """Sample the first short command after a fresh LE connection."""
    cpu.advertise()
    cpu.prepare_connect(PEER, 1)
    cpu.radio_interrupt()
    connected = cpu.next_frame()
    sample = board_packet(0x24, main_sample(11))
    before = cpu.transaction(sample)
    att = b"\x52\x27\0\x11\x29\x8a"
    cpu.prepare_rx(0, 2, pack("<HH", len(att), ATT) + att)

    def advance():
        cpu.radio_interrupt()
        return cpu.next_frame()

    trace, reply, _ = cpu.timed_transaction(sample, becomes(cpu, address, data), advance)
    after = cpu.transaction(sample)
    return connected, before, trace, reply, after


def compare_motor_boundary(elf, app, pointers, counts):
    coverage = set()
    # SPI completes when the command is in the mailbox and when it is applied.
    motors = b"\x29\x8a"
    for address, data, expected in ((controller("flashplay_length"), b"\x03", bytes(2)),
                                    (at("board", "left"), motors, motors)):
        original = Peripheral(app=app)
        rebuilt = Peripheral(elf=elf)
        load_image(rebuilt, elf)
        result = motor_boundary(original, address, data)
        require(result == motor_boundary(rebuilt, address, data),
                f"Motor DMA boundary at {address}")
        _, before, _, reply, after = result
        require(before[12:14] == bytes(2) and reply[12:14] == expected and
                after[12:14] == motors, "First motor command and interrupted SPI response")
        for packet in before, reply, after:
            require(packet == board_packet(0x24, packet[4:31]), "Motor response checksum")
        compare_state(original, rebuilt, pointers)
        coverage.update(original.coverage())
        counts["First LE motor command DMA boundary"] += 1
    return coverage


def observe_host(cpu, reports):
    """Observe the original calls, including who owns the received DMA buffer."""
    events = []

    def owner():
        task, = cpu.read(RUNNING, "I")
        return cpu.load(task+NAME, 12).split(b"\0", 1)[0]

    def write(kind, packet, size, _):
        require(owner() == b"btctrler", "H4 producer")
        # An event is on the sender's stack.
        begin, end = cpu.read(at("stacks", "begin"), "II")
        place = "stack" if begin <= packet < end else cpu.origin(packet)
        events.append(("H4", kind, place, cpu.load(packet, size)))

    def post(target, kind, count, data):
        if target == cpu.at("stack_name"):
            words = cpu.read(data, f"{count}I") if count else ()
            if kind == HOST_ACL:
                words = (cpu.origin(words[0]), *words[1:])
            events.append(("post", kind, words))

    def receive(packet, size, *_):
        require(owner() == b"btstack", "Host ACL consumer")
        cpu.acl_step = cpu.cpu.steps
        events.append(("receive", cpu.origin(packet), cpu.load(packet, size)))

    def route(packet, size, *_):
        length, = cpu.read(packet+2, "H")
        data = cpu.load(packet, length+4)
        if owner() == b"user_main":
            reports.append((cpu.origin(packet), size, data))
        else:
            require(owner() == b"btstack", "Direct ACL producer")
            # The host builds these packets on its own stack.
            events.append(("route", size, data))

    def release(packet, *_):
        require(owner() == b"btstack", "Host DMA release")
        events.append(("release", cpu.origin(packet)))

    for symbol, callback in (("h4_write", write), ("os_taskq_post_type", post),
                             ("controller_route_acl", route), ("host_acl", receive),
                             ("le_release_acl", release)):
        cpu.observe_call(symbol, callback)
    return events


def same_memory(a, b, address, length):
    expected = a.load(address, length)
    linked = b.load(b.image.moved(address), length)
    return moved_pointers(address, expected, linked, b.image.moved) == linked


class Mailboxes:
    def __init__(self):
        self.rings = {}
        self.wrapped = set()
        self.split = False

    def check(self, a, b):
        """Compare both TCBs and every published word, including after wrap."""
        names = {b"btctrler": 128, b"btstack\0": 192}
        for mail in list_entries(a, at("mailboxes")):
            task, = a.read(mail + field("Mailbox.owner"), "I")
            name = a.load(task+NAME, 8)
            if name not in names:
                continue
            words = names.pop(name)
            saved = task + field("Task.stack_words")  # After the stack pointer.
            length = size("Task") - field("Task.stack_words")
            require(same_memory(a, b, saved, length), f"{name} task context")
            queue = mail + field("Mailbox.queue")
            head, end, write, last = a.read(queue, "4I")
            count, capacity, width = a.read(queue + field("Queue.count"), "3I")
            require(width == 4 and capacity == words and head == mail+size("Mailbox") and
                    end == head+capacity*width and not (last | write) & 3 and
                    head <= last < end and head <= write < end and count <= capacity and
                    (last-head+(count+1)*width) % (end-head) == write-head,
                    f"{name} mailbox bounds")
            if name in self.rings and write < self.rings[name][2]:
                self.wrapped.add(name)
            self.rings[name] = head, end, write
            # Until the first wrap, unused words belong to freed stack pages.
            used = (end if name in self.wrapped else write)-mail
            require(same_memory(a, b, mail, used), f"{name} mailbox")
        require(not names, "Missing controller or host queue")

    def check_acl(self, cpu, packet, length):
        # A task post stores the count below its 24-bit message type,
        # then the packet pointer and its H4 length in consecutive words.
        head, end, write = self.rings[b"btstack\0"]
        words = [cpu.read(head+(write-head-i) % (end-head), "I")[0] for i in (12, 8, 4)]
        require(words == [(HOST_ACL << 8) | 2, packet, length], "Host mailbox ACL record")
        if 0 < write-head < 12:
            self.split = True

    def finish(self):
        require(self.wrapped == self.rings.keys() and self.split,
                "Both queues must wrap and one ACL record must cross the boundary")


def test_hci_host(elf, app):
    a, b = MotorTransfer(app=app), MotorTransfer(elf=elf)
    load_image(b, elf)
    pointers = boot_pointers(b.symbols)
    check_tables(a)
    check_tables(b)
    callbacks = b.at(CALLBACKS)
    pointers.bind(le_radio("callbacks"), CALLBACKS, callbacks)
    stacks = StackPair(a, b)
    trace = a.advertise()
    require(trace == b.advertise(), "LE host setup")
    host, = a.read(controller("host"), "I")
    arena, = a.read(host, "I")
    reports = ([], [])
    original, linked = observe_host(a, reports[0]), observe_host(b, reports[1])
    released = ([], [])
    for cpu, log in zip((a, b), released, strict=True):
        cpu.observe_call("le_dma_release",
                         lambda packet, *_, log=log, cpu=cpu: log.append(cpu.origin(packet)))
    counts = Counter()
    rings = Mailboxes()

    def check():
        stacks.check()
        compare_state(a, b, pointers)
        rings.check(a, b)
        require(same_memory(a, b, host, size("HciHost")) and
                same_memory(a, b, arena, 2048), "HCI host and event memory")
        require(same_memory(a, b, at("le_info"), size("le_info")), "LE controller parameters")
        link, table = a.read(le_radio("context"), "II")
        if table == CALLBACKS:
            require(same_memory(a, b, link, size("LeLink")), "LE link state")
            for transfer in list_entries(a, link+OUTSTANDING):
                require(same_memory(a, b, transfer, size("LeTransfer")), "ACL transfer")
        require(original == linked and released[0] == released[1] and reports[0] == reports[1],
                "H4, mailbox and DMA ownership trace")

    def check_events(*events):
        require(len(original) == 2*len(events), "H4 event count")
        for index, expected in enumerate(events):
            data, post = original[2*index:2*index+2]
            require(data[:2] == ("H4", 4) and data[3] == expected and
                    post == ("post", 0x400001, ()), "H4 event and host mailbox wake")

    def interrupt(burst=None):
        original.clear()
        linked.clear()
        for log in released:
            log.clear()
        if burst is not None:
            require(pending_during_switch(a, *burst) == pending_during_switch(b, *burst),
                    "Pending device interrupts during task switch")
            counts["Concurrent SPI, LE and tick"] += 1
        else:
            for cpu in (a, b):
                cpu.radio_interrupt()
        check()
        packets = advance()
        if burst is not None:
            for cpu in (a, b):
                cpu.spi_edge(DMA_IRQ)
                cpu.spi_select(False)
            check()
        return packets

    def advance():
        first = a.next_frame()
        require(first == b.next_frame(), "Scheduled LE frame")
        check()
        return [(kind, data) for kind, data in first if kind != "led"]

    def connect(peer, kind):
        for cpu in (a, b):
            cpu.prepare_connect(peer, kind)
        require(not interrupt(), "Unexpected host response to connection")
        link, = a.read(le_radio("context"), "I")
        require(a.read(link+HANDLE, "H") == (0x50,), "Connected LE handle")
        complete = (bytes.fromhex("3e130100500001") + bytes([kind]) + peer +
                    bytes.fromhex("28000200640000"))
        check_events(complete)
        counts["LE scheduled connection"] += 1
        return link

    def deliver(bank, llid, payload, burst=None):
        pointer = a.prepare_rx(bank, llid, payload)
        require(pointer == b.prepare_rx(bank, llid, payload), "RX bank address")
        return pointer, interrupt(burst)

    def receive(bank, data, channel=ATT, burst=None):
        payload = pack("<HH", len(data), channel)+data
        received = pack("<HH", 0x2050, len(payload))+payload
        pointer, packets = deliver(bank, 2, payload, burst)
        require(original[:3] == [("H4", 2, pointer, received),
                                 ("post", HOST_ACL, (pointer, len(received))),
                                 ("receive", pointer, received)], "ACL packet handoff")
        rings.check_acl(a, pointer, len(received))
        counts["LE scheduled ATT request" if channel == ATT else "LE signaling response"] += 1
        return pointer, packets

    def bank_content(index, data, llid=2):
        for cpu in (a, b):
            tx, = cpu.read(TX+4*index, "I")
            payload = tx + field("LePacket.payload")
            offset, = cpu.read(le_radio("frame.tx0_pointer")+2*index, "H")
            descriptor, = cpu.read(le_radio("frame.tx0_data")+2*index, "H")
            require(tx and cpu.at(EXCHANGE)+offset == payload and
                    descriptor & 0xFF03 == (len(data) << 8 | llid),
                    "Radio DMA pointer, length and LLID")
            header, length = cpu.read(tx + field("LePacket.header"), "HB")
            require((header >> 4 & 3, length, cpu.load(payload, length)) ==
                    (llid, len(data), data), "TX bank content")

    def control(bank, pdu, response, *events):
        # Control replies wait on a separate queue until the next radio
        # interrupt. Only ACL completions return HCI packet credits.
        rx = receive_buffer(a, bank)
        _, packets = deliver(bank, 3, pdu)
        require(not packets and released[0] == [rx], "Control packet ownership")
        check_events(*events)
        queue = le_radio("control")
        queued, = list_entries(a, queue)
        require(list(list_entries(b, queue)) == [b.image.moved(queued)] and a.read(TX, "II") == (0, 0),
                "Queued link control response")
        require(not interrupt() and not original and a.read(TX, "I") == (queued,) and
                not list(list_entries(a, queue)), "Link control service")
        bank_content(0, response, llid=3)
        acknowledge(0, completed=0)
        require(released[0] == [queued], "Link control response ownership")
        counts["LE scheduled control"] += 1

    def acknowledge(*banks, completed=1):
        for cpu in (a, b):
            cpu.complete_tx(banks)
        packets = interrupt()
        for index in banks:
            require(a.read(TX+4*index, "I") == (0,), "TX bank still in use")
        if completed:
            event = pack("<BBBHH", 0x13, 5, 1, 0x50, completed)
            require(packets == [(4, event)], "HCI completion count")
            check_events(event)
            require(a.read(link+OUTSTANDING, "II") == (link+OUTSTANDING, link+OUTSTANDING),
                    "Outstanding ACL leak")
        else:
            require(not original and not packets, "Unexpected HCI completion")
        counts["LE scheduled TX completion"] += 1

    def disconnect(bank):
        pending = a.read(TX, "II")
        _, packets = deliver(bank, 3, b"\x02\x13")
        # Four commands from the initial advertising sequence recur after
        # the link and its transfers have been torn down.
        expected = [(4, bytes.fromhex("050400500013")), (4, bytes.fromhex("fe020000"))]
        for command in (6, 8, 9, 10):
            opcode = bytes((command, 0x20))
            entry, = [p for kind, p in trace if kind == 1 and p[:2] == opcode]
            expected.extend(((1, entry), (4, b"\x0e\x04\x01"+opcode+b"\0")))
        require(packets == expected, "LE disconnect and HCI advertising restart")
        check_events(*(packet for kind, packet in expected if kind == 4))
        require(a.read(controller("control_state"), "BB") == (0, 0) and
                a.read(controller("le_subscribed"), "B") == (0,), "Host retained subscriptions")
        links = at("le_layer", "links")
        require(a.read(links, "II") == (links, links) and a.read(SLOTS, "I") == (RADIOS,) and
                a.read(le_radio("callbacks"), "I") == (at("advertiser_callbacks"),),
                "LE release and advertiser replacement")
        for packet in pending:
            if packet:
                require(released[0].count(packet) == 1, "Abandoned TX buffer was not freed once")
        counts["LE scheduled disconnect"] += 1

    def request(bank, att, response=None, *, limit=27, pending=False, wait=False, burst=None):
        pointer, packets = receive(bank, att, burst=burst)
        require(len(packets) == 1 and packets[0][0] == 2 and len(packets[0][1]) > 8,
                "Expected a single ATT response")
        if response is None:
            response = packets[0][1][8:]
        reply = pack("<HH", len(response), ATT)+response
        require(packets == [(2, pack("<HH", 0x50, len(reply))+reply)], "ATT response")
        if wait:
            require(len(original) == 3 and not advance(), "Primary service discovery delay")
        require(original[3:] == [("release", pointer)], "ACL released exactly once")
        transfer, = a.read(link+OUTSTANDING, "I")
        require(a.read(link + TX_LIMIT, "H") == (limit,), "Negotiated transmit limit")
        fragments = [reply[i:i+limit] for i in range(0, len(reply), limit)]
        require(a.read(transfer+FRAGMENTS, "B") == (len(fragments),), "Outstanding ACL fragments")
        for index, data in enumerate(fragments):
            bank_content(index, data, 1 if index else 2)
            if pending and index == len(fragments)-1:
                require(a.read(transfer+FRAGMENTS, "B") == (1,),
                        "One fragment left before termination")
                return
            acknowledge(index, completed=index+1 == len(fragments))
        return response

    def command(bank, data):
        pointer, packets = receive(bank, b"\x52\x27\0"+data)
        require(not packets and original[3:] == [("release", pointer)] and
                a.read(TX, "II") == (0, 0), "Unexpected write command response")

    stacks.skip()
    check()
    link = connect(PEER, 1)
    features = b"\x3f"+bytes(7)
    control(0, b"\x08"+features, b"\x09\x21"+bytes(7))
    control(1, b"\x0c"+VERSION, bytes.fromhex("0c 0a d605 7207"))
    require(a.load(at("le_info", "peer_features"), 8) == features and
            a.load(at("le_info", "peer_version"), 5) == VERSION,
            "Peer feature mask and version")
    request(0, b"\x02\x85\0", b"\x03\x17\0")
    request(1, b"\x0a\x0e\0", b"\x0b7.1.2.1")
    # The firmware returns all six characteristic declarations even though
    # it advertised MTU 23. Only the second bank completes this ACL packet.
    discovery = pack("<BHHH", 8, 22, 40, 0x2803)
    declarations = bytes.fromhex("0907 17000218004a2a 1900041a004c2a 1b00021c004b2a "
                                 "1d001a1e004d2a 21001a22004d2a 25001a26004d2a")
    request(0, discovery, declarations)

    # Main's board_exchange consumes CompanionFeedback at bytes 12 and 13
    # of the SPI frame. Check replacement and stop before the next sample.
    sample = bytes((80, 127, 127, 127, 127))+bytes(19)
    frame = board_packet(0x24, sample)
    for index, levels in enumerate((b"\x29\x8a", b"\x19\x06", b"\0\0")):
        if index == 1:
            for cpu in (a, b):
                cpu.arm(frame, levels)
        command(index % 2, b"\x11"+levels)
        if index == 1:
            reply = a.finish()
            require(reply == b.finish() == board_packet(0x24, reply[4:31]) and
                    reply[12:14] == levels, "Main saw partial motor feedback")
            print(f"LE RX to first motor write in emulator steps, "
                  f"factory {a.write_step}, rebuilt {b.write_step}")
            check()
            counts["SPI pending between two LE motor writes"] += 1
        reply = a.transaction(frame)
        require(reply == b.transaction(frame) == board_packet(0x24, reply[4:31]) and
                reply[12:14] == levels, "HID motor levels in the Main response")
        require(a.load(controller("sample"), 24) == sample, "Main input sample")
        check()
        counts["LE motor command to Main"] += 1

    # The identity query is silent until the UART characteristic is enabled.
    version = b"\xa5\x01"
    command(1, version)

    def direct(pointer, packets, expected, size):
        require(not packets and len(original) == 5 and original[3][0] == "route" and
                original[3][1:] == (size, expected) and original[4] == ("release", pointer),
                "Direct ACL send before RX release")

    def subscribe(bank, cccd=41):
        pointer, packets = receive(bank, pack("<BHH", 18, cccd, 1))
        require(packets == [(2, bytes.fromhex("500005000100040013"))] and
                len(original) == 3, "CCCD Write Response precedes the one-tick delay")
        bank_content(0, b"\x01\0\x04\0\x13")
        require(a.read(controller("interrupt_state"), "B") == (1,), "Host enabled notifications")
        return pointer

    pointer = subscribe(0)
    # Resuming the sleeping host after one tick adds a second transfer
    # to the list. This time each TX bank holds a complete ACL packet.
    update = pack("<HHBB5H", 12, 5, 0x12, 1, 8, 9, 9, 99, 600)
    direct(pointer, advance(), pack("<HH", 0x50, len(update))+update, 20)
    bank_content(1, update)
    acknowledge(0, 1, completed=2)
    # The Central declines the requested interval on CID 5. No further
    # update is requested, including after a later reconnect.
    pointer, packets = receive(1, pack("<BBHH", 19, 1, 2, 1), channel=5)
    require(not packets and original[3:] == [("release", pointer)] and
            a.read(controller("host_pending"), "B") == (1,), "Connection parameter response")

    # The peer's receive limits govern our transmitter and vice versa.
    # The same declarations now fit in a single link-layer packet.
    limits = pack("<4H", 100, 912, 70, 672)
    control(0, b"\x14"+limits, pack("<B4H", 21, 251, 2120, 251, 2120),
            bytes.fromhex("3e0b 075000")+limits)
    require(a.read(link + RX_LIMIT, "H") == (70,), "Negotiated receive limit")
    request(1, discovery, declarations, limit=100)

    pointer, packets = receive(1, b"\x52\x27\0"+version)
    identity = version+bytes(4)+b"\x36\x05"+bytes(11)
    value = identity+bytes([sum(identity) & 255])
    notification = input_notification(value)
    # The router sees a separate count one byte shorter than the ACL.
    direct(pointer, packets, pack("<HH", 0x2050, len(notification))+notification, 30)
    bank_content(0, notification)
    acknowledge(0)

    def send_mode(bank, mode, battery):
        pointer, packets = receive(bank, bytes((0x52, 39, 0, 0xAC, mode)))
        value = (bytes.fromhex("acc011223344ffff")+bytes((battery & 15, 0, mode)) +
                 bytes.fromhex("01008269003605fd10"))
        reply = input_notification(value)
        direct(pointer, packets, pack("<HH", 0x2050, len(reply))+reply, 30)
        return reply

    def pending(expected):
        require(a.read(controller("le_outstanding"), "B") == (len(expected),),
                "LE notification credit")
        require(a.notifications() == expected, "Flashplay report queue order")
        require(len(list(list_entries(a, link+OUTSTANDING))) == len(expected),
                "Outstanding reports")

    def retire(number, remaining):
        for cpu in (a, b):
            cpu.complete_tx(range(number))
        packets = interrupt()
        event = pack("<BBBHH", 0x13, 5, 1, 0x50, number)
        require(packets == [(4, event)], "Report completion count")
        check_events(event)
        pending(remaining)
        counts["LE scheduled TX completion"] += 1

    # The mode command itself occupies a credit. One iteration consumes
    # its length, then four input reports fill the two banks and the queue.
    enabled = send_mode(1, 1, 80)
    waiting = [enabled]
    pending(waiting)
    for axis in range(11, 17):
        sample = main_sample(axis)
        frame = board_packet(0x24, sample)
        require(a.transaction(frame) == b.transaction(frame), "Main direct input SPI")
        require(a.load(controller("sample"), 24) == sample, "Direct input sample")
        require(not advance(), "Unexpected HCI transport during direct input")
        if 12 <= axis <= 15:
            waiting.append(direct_report(axis))
        pending(waiting)
        counts["Main sample to LE"] += 1
    # User input runs before the host returns the first two credits. It
    # can submit sample 16 only in the next frame, before mode 0 arrives.
    retire(2, waiting[2:])
    disabled = send_mode(0, 0, 77)
    waiting = waiting[2:]+[direct_report(16), disabled]
    pending(waiting)
    for count in (2, 2, 1):
        waiting = waiting[count:]
        retire(count, waiting)
    expected = [(30, pack("<HH", 0x2050, 27)+direct_report(i)) for i in range(12, 17)]

    disconnect(0)

    # A different, public address gets the freed handle. The subscription
    # belongs to the old connection, but the parameter request is still
    # pending after the restart. A repeated subscription waits one tick
    # again without sending a second update.
    link = connect(bytes(range(1, 7)), 0)
    cccd = discover_hid(request)
    require(cccd == 41, "UART TX CCCD")
    command(0, version)
    require(a.read(controller("host_pending"), "B") == (1,), "Parameter request remains pending")
    pointer = subscribe(1, cccd)
    require(not advance() and original[3:] == [("release", pointer)] and
            a.read(TX+4, "I") == (0,), "Duplicate connection parameter request")
    acknowledge(0)
    for index in range(8):
        burst = main_sample(76+index), index < 4
        request(index & 1, b"\x0a\x0e\0", b"\x0b7.1.2.1", burst=burst)
    # Terminate while the second DMA bank still owns the continuation.
    request(0, discovery, declarations, pending=True)
    disconnect(1)
    require([entry[1:] for entry in reports[0]] == expected, "Direct input ACL reports")
    rings.finish()
    stacks.finish(tasks=8)
    require(guard_failure(a) == guard_failure(b), "SWI reset sequence")
    counts["SWI stack guard reset"] += 1
    boundary = compare_motor_boundary(elf, app, pointers, counts)
    return counts, a.coverage() | boundary
