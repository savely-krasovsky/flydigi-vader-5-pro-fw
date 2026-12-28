"""TWS data callbacks with real BR/EDR pools, receive queues and slot timers."""

from struct import pack

import pytest

from addresses import field, size
from board import controller
from machine import require
from test_diff_acl_receive import RECEIVED, enqueue
from test_diff_le import list_entries
from test_diff_radio_rx import notification
from test_diff_sniff import FIRST, LINKS, classic, radio_link
from test_diff_tws import DATA, OUTPUT, PENDING, tws_setup

STATE, STATE_SIZE = controller("tws_data"), size("TwsDataState")
AUDIO = 0x40


def setup(elf, app):
    pair = tws_setup(elf, app)
    pair.windows += ((STATE, STATE_SIZE),)
    for cpu in pair.both:
        cpu.write(STATE, "B", 1)
        cpu.write(classic("audio_channel"), "HH", AUDIO, 120)
        cpu.write(radio_link("test"), "I", LINKS+320)
    return pair


def pending(pair, clock, seq, flags=0, channel=AUDIO, size=12, kind=2, payload=b""):
    data = pack("<HH", size, channel) + payload
    ptr = enqueue(pair, kind, data, max(len(data), 64), PENDING)
    for cpu in pair.both:
        cpu.write(ptr + field("ReceivePacket.tws_flags"), "B3xII", flags, clock, seq)
    return ptr


def build(pair):
    return pair.call("tws_data_build", FIRST, OUTPUT, 0, result=True, budget=50000)


def exchange(pair, length, output=OUTPUT):
    return pair.call("tws_data_exchange", FIRST, DATA, length, output,
                     result=True, budget=30000)


def check_request_snapshot(pair):
    # Mirror the output through the emulator's I/O callback. Clear the pending
    # count as the request type is published, between the two header stores.
    mirror = 0x30000
    for cpu in pair.both:
        cpu.write(controller("tws_data.missing_count"), "B", 3)
        cpu.write(controller("tws_data.missing"), "3I", 1, 2, 3)
        cpu.write(controller("tws_data.acknowledged"), "I", 0x11223344)
        cpu.store(OUTPUT, b"Z"*20)

        def observe(address, width, write, value, cpu=cpu):
            offset = address - mirror
            if not 0 <= offset < 20:
                return cpu.mmio(address, width, write, value)
            if write:
                if offset == 4:
                    require(width == 1 and value == 1, "Clock request type")
                    cpu.write(controller("tws_data.missing_count"), "B", 0)
                cpu.store(OUTPUT+offset, value.to_bytes(width, "little"))
                return 0
            return int.from_bytes(cpu.load(OUTPUT+offset, width), "little")

        cpu.cpu.set_mmio(observe)
    size = pair.call("tws_data_build", FIRST, mirror, 0, result=True)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(controller("tws_data.missing_count"), "B") == (0,),
                "Pending count cleared")
        expected = pack("<IBB2s3I", 0x11223344, 1, 3, b"ZZ", 1, 2, 3)
        require(size == len(expected) and cpu.load(OUTPUT, size) == expected,
                "Request keeps the count sampled before writing its type")


def test_requests(elf, app):
    pair = setup(elf, app)
    dirty = bytes(range(STATE_SIZE))
    for cpu in pair.both:
        cpu.store(STATE, dirty)
    for event in (21, 23, 28, 30, 32, 0x116):
        pair.call("tws_data_event", FIRST, event, 0)
        require(pair.factory.load(STATE, STATE_SIZE) == dirty, "Unexpected TWS event")
    for _ in range(2):
        pair.call("tws_data_event", FIRST, 22, 0)
        require(pair.factory.load(STATE, STATE_SIZE) == b"\x01" + bytes(STATE_SIZE-1),
                "Reset all data state")
        require(build(pair) == 4 and pair.factory.load(OUTPUT, 4) == bytes(4),
                "No stale acknowledgement after reset")
    for count in (0, 1, 3, 11, 12, 255):
        for cpu in pair.both:
            cpu.write(controller("tws_data.missing_count"), "B", count)
            cpu.write(controller("tws_data.missing"), "12I", *range(1, 13))
            cpu.write(controller("tws_data.acknowledged"), "I", 0x11223344)
            cpu.store(OUTPUT, b"\x5a"*128)
        size = build(pair)
        expected = pack("<I", 0x11223344)
        if count:
            expected += pack("<BB2s", 1, count, b"ZZ")
            if count < 12:
                expected += pack(f"<{count}I", *range(1, count+1))
        require(size == len(expected) and pair.factory.load(OUTPUT, size) == expected,
                f"Request with {count} missing clocks")
    check_request_snapshot(pair)
    for cpu in pair.both:
        cpu.write(STATE, "B", 0)
    require(not build(pair), "Channel off")

    # A pending discard is processed even when the data channel is off.
    # An already announced packet stays queued for its acknowledgment.
    announced = pending(pair, 100, 1, 1)
    pending(pair, 20, 2)
    for cpu in pair.both:
        cpu.write(controller("tws_data.discard_count"), "B", 1)
        cpu.write(controller("tws_data.discard"), "I", 20)
    require(not build(pair), "Disabled channel has no request")
    require(pair.factory.read(controller("tws_data.discard_count"), "B") == (0,) and
            pair.factory.read(PENDING, "II") == (announced, announced),
            "Discard before channel check")

    remaining = pending(pair, 200, 2, 1, AUDIO+1)
    pending(pair, 300, 3)
    pending(pair, 400, 4)
    for cpu in pair.both:
        cpu.write(controller("tws_data.discard_count"), "B", 2)
        cpu.write(controller("tws_data.offset"), "HII", 9, 300, 400)
        cpu.write(controller("tws_data.received"), "I", 123)
        cpu.write(DATA, "IBB2xI", 0, 1, 1, 100)
        cpu.store(OUTPUT, bytes(128))
    require(not exchange(pair, 12, 0), "No response buffer")
    require(exchange(pair, 12) == 20, "Two clocks discarded and one acknowledged")
    require(pair.factory.read(OUTPUT, "BBHIIII") ==
            (1, 1, 9, 123, 4, 200, 2), "Pending clock and sequence")
    require(pair.factory.read(PENDING, "II") == (remaining, remaining), "Discarded frames")
    for cpu in pair.both:
        cpu.write(DATA, "I", 2)
        cpu.write(radio_link("rx_pending"), "B", 1)
    require(exchange(pair, 4) == 8 and not pair.factory.read(OUTPUT+1, "B")[0], "Busy peer")
    pending(pair, 500, 3)
    require(exchange(pair, 4) == 20, "Return new sequence")
    for cpu in pair.both:
        cpu.write(DATA, "IBB", 0, 1, 255)
    require(exchange(pair, 8) == 20, "Flush audio only")
    require(pair.factory.read(OUTPUT+12, "I") == (200,), "Keep other channels")

    # An obsolete first clock must not advance the packet cursor. The second
    # clock can still discard that packet, skipping previously announced data.
    pending(pair, 600, 4)
    for cpu in pair.both:
        cpu.write(controller("tws_data.discard_count"), "B", 2)
        cpu.write(controller("tws_data.discard"), "II", 550, 600)
        cpu.write(DATA, "I", 0)
    require(exchange(pair, 4) == 20, "Match the second clock against the same packet")
    require(pair.factory.read(controller("tws_data.discard_count"), "B") == (0,),
            "Both discard clocks consumed")
    require(pair.factory.read(PENDING, "II") == (remaining, remaining),
            "Keep the announced packet ahead of the discarded one")
    return pair.results()


def test_recovery(elf, app):
    pair = setup(elf, app)
    for cpu in pair.both:
        cpu.write(classic("audio_open"), "B", 1)
    build(pair)
    ready = pending(pair, 10, 1, size=5120)
    other = pending(pair, 20, 2, channel=AUDIO+1)
    control = pending(pair, 30, 3, kind=3)
    pending(pair, 0, 4, kind=3)
    pending(pair, 50, 5, kind=1)
    for cpu in pair.both:
        cpu.write(classic("audio_packet_size"), "H", 0x4000)
    for count in range(1, 9):
        build(pair)
        require(pair.factory.read(controller("tws_data.audio"), "B") == (count,),
                "Consecutive stalls")
    require(pair.factory.read(controller("tws_data.audio.recovery"), "B") == (2,),
            "Await audio refill")
    require(pair.factory.read(OUTPUT+5, "B") == (255,), "Flush request")
    require(pair.factory.read(PENDING, "II") == (other, control), "Keep non-audio data")
    notification(pair)
    build(pair)
    for cpu in pair.both:
        cpu.write(controller("tws_state"), "B", 2)
    pending(pair, 60, 6, size=4096)
    build(pair)
    notification(pair)
    require(pair.factory.read(controller("tws_data.audio"), "BB") == (8, 2),
            "Refill restores window")
    require(pair.factory.read(RECEIVED, "I") == (ready,), "Returned to ACL queue")
    for _ in range(8):
        build(pair)
    require(pair.factory.read(controller("tws_data.audio"), "BB") == (0, 0), "End audio recovery")
    build(pair)
    return pair.results()


REPLY, CONTEXT, CONSUMER, POOL = 0x19800, 0x19F00, 0x19F04, 0x1A000


def transfer(elf, app, pool_size=8192):
    pair = setup(elf, app)
    for cpu in pair.both:
        cpu.write(controller("tws_tx"), "I", POOL)
        cpu.store(STATE, b"\xee"*STATE_SIZE)
    pair.windows += ((POOL, pool_size), (REPLY, 512), (CONTEXT, 4))
    pair.call("buffer_init", POOL, pool_size, result=True)
    pair.call("tws_data_event", FIRST, 22, 0)
    require(pair.factory.load(STATE, STATE_SIZE) == b"\x01"+bytes(STATE_SIZE-1), "Channel reset")
    return pair


def reply_data(pair, clocks=(), ready=1, received=0, offset=0):
    reply = pack("<BBHI", len(clocks), ready, offset, received)
    for i, clock in enumerate(clocks):
        reply += pack("<H2xII", 44, clock, 1000+i)
    for cpu in pair.both:
        cpu.store(REPLY, reply)
    return len(reply)


def respond(pair, clocks=(), ready=1, received=0, offset=0):
    size = reply_data(pair, clocks, ready, received, offset)
    pair.call("tws_data_receive", FIRST, REPLY, size, budget=100000)


class FragmentReady(Exception):
    """The controller handed off a packet to the absent peer."""


def watch_fragments(pair):
    def stop(node, head, *_):
        if head == QUEUE:
            raise FragmentReady(node - field("TransmitPacket.queue"))

    for cpu in pair.both:
        cpu.observe_call(cpu.symbols["tws_list_append"], stop)


def capture_fragment(pair, name, *args):
    """Observe one packet at the list boundary without resuming the producer."""
    captured = []
    for cpu in pair.both:
        try:
            cpu.call(cpu.symbols[name], FIRST, *args, budget=100000)
        except FragmentReady as fragment:
            ptr, = fragment.args
            size, = cpu.read(ptr + field("TransmitPacket.length"), "H")
            captured.append((ptr, size))
        else:
            raise AssertionError("Missing transmit fragment")
    pair.check(name)
    require(captured[0] == captured[1], "Fragment pointer and length")
    return captured[0]


def capture_reply(pair, clocks=()):
    return capture_fragment(pair, "tws_data_receive", REPLY, reply_data(pair, clocks))


def test_receive(elf, app):
    # The reply needs a full-size TX buffer. Even when allocation fails,
    # the controller has already processed its pending acknowledgements.
    pair = transfer(elf, app, 512)
    first = pending(pair, 22, 8)
    second = pending(pair, 23, 9)
    third = pending(pair, 24, 10)
    respond(pair, ready=0)
    require(pair.factory.read(first + field("ReceivePacket.tws_flags"), "B") == (0,),
            "Peer not ready")
    respond(pair, (20, 21, 22, 23))
    require(pair.factory.read(controller("tws_data.missing"), "II") == (20, 21),
            "Skipped clock values")
    require(pair.factory.read(controller("tws_data.acknowledged"), "I") == (1003,),
            "Acknowledged sequence")
    require(pair.factory.read(third + field("ReceivePacket.tws_flags"), "B") == (3,), "No TX space")
    respond(pair, (24,), received=9, offset=2)
    require(pair.factory.read(second + field("ReceivePacket.offset"), "H") == (2,),
            "Partial acknowledgement")
    require(pair.factory.read(RECEIVED, "II") == (first, first), "First packet delivered")
    require(pair.factory.read(controller("tws_data.acknowledged"), "I") == (1000,),
            "Announced packet confirmed")
    counts, visited = pair.results()

    # Stop before the first queue operation. There is no transmit peer on
    # this board, but the complete first fragment is observable after shrink.
    pair = transfer(elf, app)
    payload = bytes(range(212))*3
    packet = pending(pair, 303, 3, payload=payload, size=len(payload))
    watch_fragments(pair)
    ptr, size = capture_reply(pair, (300, 301, 302))
    for cpu in pair.both:
        require(POOL < ptr < POOL+8192 and size == 679, "Pending transmit extent")
        frame = cpu.load(ptr + field("TransmitPacket.data"), size)
        require(frame[12:14] == bytes((1, 1)) and frame[16:20] == pack("<I", 300),
                "Oldest missing clock")
        require(frame[20:26] == pack("<BBHH", 0, 2, 640, 0), "First fragment after clocks")
        require(frame[40:] == pack("<HH", len(payload), AUDIO)+payload[:-1], "First payload")
        require(cpu.read(packet + field("ReceivePacket.offset"), "H") == (639,),
                "One byte left for the continuation")
    more, hits = pair.results()
    return counts + more, visited | hits


# Only the isolated transport tests install a queue in the absent peer's
# user slot. At a null base that slot overlaps p33_read after startup.
QUEUE = field("RadioLink.user")


def isolated_transfer(elf, app):
    def reject_read(*_):
        raise AssertionError("P33 read while the queue occupies its RAM")

    pair = transfer(elf, app)
    # Decode startup before changing RAM. A later decode of a P33 PC
    # would see the queue pointers instead of the instructions we ran.
    pair.startup_coverage = pair.factory.coverage()
    pair.factory.visited.clear()
    for cpu in pair.both:
        cpu.hook(cpu.symbols["p33_read"], reject_read)
        cpu.write(QUEUE, "II", QUEUE, QUEUE)
    pair.windows += ((QUEUE, 8),)
    return pair


def isolated_results(pair):
    counts, hits = pair.results()
    return counts, pair.startup_coverage | hits


def packets(pair):
    node, = pair.factory.read(QUEUE, "I")
    result = []
    while node != QUEUE:
        require(POOL < node < POOL+8192 and len(result) < 50, "Transmit queue")
        ptr = node - field("TransmitPacket.queue")
        size, = pair.factory.read(ptr + field("TransmitPacket.length"), "H")
        require(pair.factory.read(ptr + field("TransmitPacket.data[0]"), "HBB") == (size-4, 6, 1),
                "Data channel header")
        result.append((ptr, pair.factory.load(ptr + field("TransmitPacket.data"), size)))
        node, = pair.factory.read(node, "I")
    return result


def complete(pair, ptr):
    event, = pair.factory.read(ptr + field("TransmitPacket.event_after"), "B")
    for cpu in pair.both:
        cpu.write(CONTEXT, "I", ptr)
    pair.call("tws_data_event", FIRST, event, CONTEXT, budget=50000)
    pair.call("transmit_release", ptr)


def check_completion(elf, app, *, more):
    # Each handoff ends the producing call. The consumer has a separate
    # list for transmit_release to unlink from, without using the peer slot.
    pair = transfer(elf, app)
    watch_fragments(pair)
    before = [(cpu.load(0, 8), cpu.load(QUEUE, 8)) for cpu in pair.both]
    pair.windows += ((CONSUMER, 8),)
    free = pair.call("buffer_largest", POOL, result=True)
    posts = [[], []]
    detached = [[], []]
    sent = []

    def check_delivery(received, waiting):
        require(posts[0] == posts[1] == [(LINKS, 1, 5)], "Single receive notification")
        for cpu in pair.both:
            require(list(list_entries(cpu, RECEIVED)) == received and
                    list(list_entries(cpu, PENDING)) == waiting, "Retire completed packets")

    def check_list(cpu, log):
        require(list(list_entries(cpu, CONSUMER)) ==
                [ptr + field("TransmitPacket.queue") for ptr in sent[len(log):]],
                "Consumer owns outstanding TX packets in order")

    for cpu, seen, released in zip(pair.both, posts, detached, strict=True):
        cpu.write(CONSUMER, "II", CONSUMER, CONSUMER)

        def observe_release(address, *_, cpu=cpu, log=released):
            # Buffer shrink may release a split-off tail as well.
            if address in sent:
                node = address + field("TransmitPacket.queue")
                require(cpu.read(node, "II") == (node, node),
                        "Detach TX packet before returning it to the pool")
                log.append(address)
                check_list(cpu, log)

        cpu.observe_call(cpu.symbols["buffer_release"], observe_release)
        cpu.observe_call(cpu.symbols["controller_post_link"],
                         lambda link, count, event, *_, log=seen: log.append((link, count, event)))

    def accept(fragment, event, clock, sequence, previous, payload):
        ptr, size = fragment
        frame = ptr + field("TransmitPacket.data")
        data = pack("<HH", len(payload), AUDIO)+payload
        require(POOL < ptr < POOL+8192 and size == 32+len(data), "TX fragment size")
        require(pair.factory.read(ptr + field("TransmitPacket.event_after"), "B") == (event,) and
                pair.factory.read(ptr + field("TransmitPacket.payload_header"), "I") == (sequence,),
                "Completion event and sequence")
        require(pair.factory.read(ptr + field("TransmitPacket.data[0]"), "HBBB3xI") ==
                (size-4, 6, 1, event == 31, 1000 if event == 31 else 0), "Data channel header")
        require(pair.factory.read(frame+12, "BBHH2xIII") ==
                (0, 2, len(data), 0, clock, sequence, previous), "Extent and clock chain")
        require(pair.factory.load(frame+32, len(data)) == data, "Complete payload")
        pair.call("tws_list_append", ptr + field("TransmitPacket.queue"), CONSUMER)
        sent.append(ptr)
        for cpu, log in zip(pair.both, detached, strict=True):
            check_list(cpu, log)
        return ptr

    prefix = pending(pair, 99, 6, size=5, payload=b"prior")
    first = pending(pair, 100, 7, size=5, payload=b"hello")
    expected = [prefix, first]
    if more:
        second = pending(pair, 101, 8, size=4, payload=b"good")
        third = pending(pair, 102, 9, size=5, payload=b"world")
        expected += [second, third]
    ptr = accept(capture_reply(pair, (99,)), 29 if more else 31, 100, 7, 99, b"hello")
    if more:
        # The first MORE callback must allocate and fill a new TX packet.
        for cpu in pair.both:
            cpu.write(CONTEXT, "I", ptr)
        fragment = capture_fragment(pair, "tws_data_event", 29, CONTEXT)
        pair.call("transmit_release", ptr)
        middle = accept(fragment, 29, 101, 8, 0, b"good")
        check_delivery([prefix, first], [second, third])
        # Another reply arrives while the middle packet is still in flight.
        # The second MORE callback must not retransmit the copied last packet.
        ptr = accept(capture_reply(pair), 31, 102, 9, 0, b"world")
        complete(pair, middle)
        check_delivery([prefix, first, second], [third])

    # A late arrival must remain pending after the last callback.
    late = pending(pair, 103, 10, size=4, payload=b"late")
    complete(pair, ptr)
    require(detached[0] == detached[1] == sent, "Release each TX packet once in order")
    check_delivery(expected, [late])
    notification(pair)
    require(pair.call("buffer_largest", POOL, result=True) == free, "Released TX pool")
    for cpu, (zero, code) in zip(pair.both, before, strict=True):
        if cpu.ram_order is not None:
            require(cpu.ram_order.writes == cpu.ram_order.transfers == 0, "Access to low RAM")
        require(cpu.load(0, 8) == zero and cpu.load(QUEUE, 8) == code, "Low RAM or P33 changed")
    return pair.results()


def test_completion(elf, app):
    counts, hits = check_completion(elf, app, more=False)
    more, extra = check_completion(elf, app, more=True)
    return counts + more, hits | extra


@pytest.mark.tws_queue
def test_transfer(elf, app):
    pair = isolated_transfer(elf, app)
    first = pending(pair, 100, 1)
    payload = bytes(range(256))*6
    second = pending(pair, 200, 2, payload=payload, size=len(payload))
    respond(pair, ready=0)
    require(pair.factory.read(first + field("ReceivePacket.tws_flags"), "B") == (0,),
            "Peer not ready")
    idle, frame = packets(pair)[0]
    require(len(frame) == 12, "Empty response")
    complete(pair, idle)
    respond(pair, (100,))
    fragments = packets(pair)
    require([len(data) for _, data in fragments] == [679, 679, 278], "Fragment lengths")
    received = bytearray()
    for i, (ptr, data) in enumerate(fragments):
        last = i == 2
        require(data[4] == last and data[12:14] == bytes([0, 2]), "Fragment flags")
        require(pair.factory.read(ptr + field("TransmitPacket.event_after"), "B") ==
                (31 if last else 0,), "Completion event")
        frame = ptr + field("TransmitPacket.data")
        require(pair.factory.read(frame+14, "HH") == (1540-len(received), len(received)),
                "Fragment extent")
        require(pair.factory.read(frame+20, "III") == (200, 2, 0 if i else 100), "Clock chain")
        received += data[32:]
    require(received == pack("<HH", len(payload), AUDIO)+payload, "Reassembled data")
    require(pair.factory.read(second + field("ReceivePacket.offset"), "H") == (1540,),
            "Copied packet")
    for ptr, _ in fragments:
        complete(pair, ptr)
    require(pair.factory.read(PENDING, "II") == (PENDING, PENDING), "Completed sequence")
    require(pair.factory.read(RECEIVED, "II") == (first, second), "Return in order")
    notification(pair)

    # A clock request and a retransmission can share the first response.
    # Its eight extra bytes reduce the first fragment from 647 to 639.
    payload = bytes(range(212))*3
    pending(pair, 303, 3, payload=payload, size=len(payload))
    respond(pair, (300, 301, 302))
    (start, first_frame), (end, last_frame) = packets(pair)
    require(len(first_frame) == 679 and len(last_frame) == 33, "Clock and fragment boundary")
    require(first_frame[12:14] == bytes((1, 1)) and first_frame[16:20] == pack("<I", 300),
            "Report the oldest missing clock")
    require(start == fragments[0][0] and first_frame[14:16] == pack("<H", len(received)),
            "Reserved clock-list bytes retain the old fragment length in a reused packet")
    require(first_frame[20:26] == pack("<BBHH", 0, 2, 640, 0), "First fragment follows clocks")
    require(last_frame[12:18] == pack("<BBHH", 0, 2, 1, 639), "One-byte continuation")
    require(first_frame[40:]+last_frame[32:] == pack("<HH", len(payload), AUDIO)+payload,
            "Reassemble the packet after its clock list")
    complete(pair, start)
    complete(pair, end)
    require(pair.factory.read(PENDING, "II") == (PENDING, PENDING), "Retire the retransmission")
    return isolated_results(pair)


@pytest.mark.tws_queue
def test_missing(elf, app):
    pair = isolated_transfer(elf, app)
    first = pending(pair, 22, 8)
    second = pending(pair, 23, 9)
    pending(pair, 24, 10)
    respond(pair, (20, 21, 22, 23, 24, 25, 26, 27))
    ptr, frame = packets(pair)[0]
    require(pair.factory.read(REPLY, "B") == (2,), "Reserve last two descriptors")
    require(frame[12:] == pack("<BB2xIII", 1, 3, 20, 21, 25), "Clock gaps")
    require(pair.factory.read(controller("tws_data.acknowledged"), "I") == (1004,),
            "Last matching descriptor")
    respond(pair, (24,), received=9, offset=2)
    require(pair.factory.read(second + field("ReceivePacket.offset"), "H") == (2,),
            "Partial acknowledgement")
    require(pair.factory.read(RECEIVED, "II") == (first, first), "First packet delivered")
    notification(pair)
    complete(pair, ptr)
    respond(pair, range(18))
    require(pair.factory.read(controller("tws_data.missing_count"), "B") == (12,),
            "Clock list full")
    require(pair.factory.read(REPLY, "B") == (6,), "Stop at twelve missing entries")
    return isolated_results(pair)


@pytest.mark.tws_queue
def test_retransmit(elf, app):
    pair = isolated_transfer(elf, app)
    first = pending(pair, 17, 31, payload=b"hello")
    second = pending(pair, 18, 32, payload=b"world")
    respond(pair)
    (start, a), (end, b) = packets(pair)
    require(a[32:] == b"\x0c\x00@\x00hello" and b[32:] == b"\x0c\x00@\x00world",
            "Separate retransmissions")
    require(pair.factory.read(start + field("TransmitPacket.event_after"), "B") == (29,),
            "Intermediate sequence")
    complete(pair, start)
    require(pair.factory.read(RECEIVED, "II") == (first, first), "Complete one packet")
    require(pair.factory.read(PENDING, "II") == (second, second), "Retain next sequence")
    notification(pair)
    complete(pair, end)
    require(not packets(pair), "No duplicate after completion")
    # With no room for the initial response, announced data stays pending.
    for cpu in pair.both:
        cpu.store(controller("tws_rx_state"), bytes(1))
    pair.call("buffer_init", POOL, 512, result=True)
    waiting = pending(pair, 19, 33)
    respond(pair)
    require(not packets(pair) and
            pair.factory.read(waiting + field("ReceivePacket.tws_flags"), "B") == (3,),
            "No TX space")
    return isolated_results(pair)


ISOLATED_TRANSFERS = (test_transfer, test_missing, test_retransmit)
