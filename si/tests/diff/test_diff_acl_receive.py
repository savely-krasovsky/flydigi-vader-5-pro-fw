"""Reassemble Classic ACL fragments and check host and audio ownership."""

from struct import pack

from addresses import at, field
from machine import require
from test_diff_discovery import DATA, READY, DiscoveryPort, intervals
from test_diff_link_control import ROLE
from test_diff_sniff import FIRST, LINKS, classic, radio_link, setup
from timers import HANDLER

WRITE = 0x1DF6540
TRANSPORT = 0x19200
PENDING = classic("pending_acl")
RECEIVED = radio_link("received")


def prepare(elf, app, port=DiscoveryPort):
    pair = setup(elf, app, port)
    for cpu in pair.both:
        cpu.write(PENDING, "II", PENDING, PENDING)
        cpu.write(at("hci_transport"), "I", TRANSPORT)
        cpu.write(TRANSPORT + field("HciTransport.write"), "I", WRITE)
        cpu.hook(WRITE, lambda kind, ptr, length, _, m=cpu:
                 m.events.append((kind, m.origin(ptr), m.load(ptr, length))))
        cpu.write(classic("role_handler"), "I", ROLE)
        cpu.hook(ROLE, lambda connection, ptr, request, _, m=cpu:
                 m.events.append((m.origin(connection), m.origin(ptr), m.read(request, "I"))) or 0)
    return pair


def enqueue(pair, llid, data, size=64, queue=RECEIVED):
    ptr = pair.call("receive_alloc", 0, size, result=True)
    require(ptr and len(data) <= size, "Receive allocation")
    for cpu in pair.both:
        cpu.write(ptr + field("ReceivePacket.length"), "HB", len(data), llid)
        cpu.store(ptr + field("ReceivePacket.data"), data)
    pair.call("receive_enqueue", queue, ptr)
    return ptr


def receive(pair, *events):
    pair.call("lmp_receive", FIRST, budget=50000)
    for cpu in pair.both:
        require(cpu.events == list(events), f"ACL events {cpu.events!r}")
        require(cpu.read(classic("busy"), "B") == (0,), "Receive complete")
        require(cpu.read(RECEIVED, "II") == (RECEIVED, RECEIVED), "Radio queue empty")


def delivery(ptr, data):
    return 2, ptr + field("ReceivePacket.hci"), pack("<HH", 0x2008, len(data)) + data


def receive_handoff(pair):
    # Back the CPU callback window with a normal connection record. Swap
    # its radio link at the busy store, before the first queue is selected.
    address = 0x30000
    active = LINKS + 320
    queue = active + field("RadioLink.received")
    packets = [enqueue(pair, 3, data, queue=queue) for data in (b"\x02\0", b"\x06\0")]
    for cpu in pair.both:
        def observe(location, width, write, value, cpu=cpu):
            offset = location - address
            if not 0 <= offset <= 144 - width:
                return cpu.mmio(location, width, write, value)
            if write:
                cpu.store(FIRST+offset, value.to_bytes(width, "little"))
                if offset == 8 and value == 1:
                    cpu.write(classic("link"), "I", active)
            else:
                return int.from_bytes(cpu.load(FIRST+offset, width), "little")

        def dispatch(connection, packet, command, _, cpu=cpu):
            cpu.events.append((connection, cpu.origin(packet), cpu.call_stack-command,
                               cpu.read(command, "I")[0]))
            return 0

        cpu.cpu.set_mmio(observe)
        cpu.hook(ROLE, dispatch)
    pair.call("lmp_receive", address, budget=50000)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        # Eleven saved words and one command word shared across the batch.
        require(cpu.events == [(address, ptr, 48, 0) for ptr in packets],
                f"Control packet dispatch {cpu.events}")
        require(cpu.read(classic("busy"), "B") == (0,) and cpu.read(queue, "II") == (queue, queue),
                "Busy cleared after draining the replacement link")
        cpu.write(classic("link"), "I", LINKS)


def test_acl_receive(elf, app):
    pair = prepare(elf, app)
    pair.call("lmp_receive", 0)
    pair.call("radio_release_packet", 0)
    receive(pair)
    pair.call("classic_release_acl", 0)
    for cpu in pair.both:
        require(cpu.read(at("classic_rx_resumed"), "B") == (0,), "No ACL buffer returned")
    data = pack("<HH", 16, 0x41) + bytes(range(16))
    for split in range(4, len(data)+1):
        first = enqueue(pair, 2, data[:split])
        if split < len(data):
            receive(pair)
            require(pair.factory.read(classic("fragment"), "I") == (first,),
                    "Partial packet retained")
            for i in range(split, len(data), 5):
                enqueue(pair, 1, data[i:i+5])
        receive(pair, delivery(first, data))
        require(pair.factory.read(classic("fragment"), "I") == (0,), "Packet complete")
        pair.call("classic_release_acl", first + field("ReceivePacket.hci"))
        for cpu in pair.both:
            require(cpu.read(at("classic_rx_resumed"), "B") == (1,), "Resume receive slot")
            cpu.write(at("classic_rx_resumed"), "B", 0)
    enqueue(pair, 1, b"orphan")
    enqueue(pair, 2, data[:-1])
    enqueue(pair, 1, b"excess")
    receive(pair)
    require(pair.factory.read(classic("fragment"), "I") == (0,), "Dropped oversized continuation")
    enqueue(pair, 2, data[:4])
    control = enqueue(pair, 3, b"\x02\0")
    second = enqueue(pair, 2, data)
    receive(pair, (FIRST, control, (0,)), delivery(second, data))
    pair.call("radio_release_packet", second)
    receive_handoff(pair)
    timeout = pair.call("timer_add", FIRST, HANDLER, 2000, result=True)
    require(timeout and intervals(pair) == [2000], "Initial connection timeout")
    for cpu in pair.both:
        cpu.write(classic("timer"), "H", timeout)
        cpu.write(radio_link("discard_acl"), "B", 1)
    enqueue(pair, 2, data)
    receive(pair)
    require(intervals(pair) == [10000], "Discarded ACL data still refreshes the timeout")
    return pair.results()


def test_queue(elf, app):
    pair = prepare(elf, app)
    for cpu in pair.both:
        cpu.write(classic("audio_open"), "B", 1)
        cpu.write(classic("audio_channel"), "H", 0x41)
        cpu.write(classic("audio_ready"), "I", READY)
    data = pack("<HH", 3, 0x41) + b"abc"
    audio = enqueue(pair, 2, data)
    receive(pair)
    require(pair.factory.read(PENDING, "II") == (audio, audio), "Audio packet retained")
    require(pair.factory.load(audio + field("ReceivePacket.hold"), 3) == b"\1\1\1",
            "Audio ownership")
    discard = enqueue(pair, 2, data, queue=PENDING)
    for cpu in pair.both:
        cpu.write(discard + field("ReceivePacket.discard"), "B", 1)
    first = enqueue(pair, 2, data, queue=PENDING)
    second = enqueue(pair, 2, data, queue=PENDING)
    for ptr in (first, second):
        pair.call("lmp_resume_acl", FIRST)
        for cpu in pair.both:
            require(cpu.events == [(2, ptr + field("ReceivePacket.hci"), bytes(4)+data)],
                    "One queued ACL per resume")
        pair.call("radio_release_packet", ptr)
    for cpu in pair.both:
        cpu.write(audio + field("ReceivePacket.discard"), "B", 1)
        cpu.write(DATA, "II", FIRST, 0xc35)
    pair.call("lmp_connection_command", DATA)
    for cpu in pair.both:
        require(cpu.events == [(FIRST, 0, (0xc35,))], "Resume acknowledged without retransmission")
    require(pair.factory.read(PENDING, "II") == (PENDING, PENDING), "Pending queue drained")
    return pair.results()


def test_audio(elf, app):
    from test_diff_radio_rx import setup

    pair = setup(elf, app)
    audio = pack("<HH", 310, 0x41) + b"music"
    control = pack("<HH", 4, 0x42) + b"data"
    for cpu in pair.both:
        cpu.write(classic("audio_channel"), "HHH", 0x41, 100, 1)
    orphan = enqueue(pair, 1, b"orphan")
    enqueue(pair, 2, audio)
    enqueue(pair, 1, b"fragment")
    command = enqueue(pair, 3, b"\x06\x20")
    enqueue(pair, 1, b"tail")
    other = enqueue(pair, 2, control)
    last = enqueue(pair, 1, b"next")
    held = enqueue(pair, 2, audio, queue=PENDING)
    keep = enqueue(pair, 2, control, queue=PENDING)
    for cpu in pair.both:
        cpu.write(held + field("ReceivePacket.audio"), "B", 1)
        cpu.write(keep + field("ReceivePacket.audio"), "B", 2)
    for enabled, state, total in ((0, 0, 0), (1, 8, 0), (1, 0, 315)):
        for cpu in pair.both:
            cpu.write(classic("audio_open"), "B", enabled)
            cpu.write(classic("state"), "I", state)
        size = pair.call("lmp_audio_queued", FIRST, result=True)
        require(size == total, "Announced and retained audio bytes")
    pair.call("lmp_discard_audio", FIRST)
    require(pair.factory.read(PENDING, "II") == (keep, keep), "Preserve host packets")
    for node, following in zip((RECEIVED, orphan, command, other, last),
                               (orphan, command, other, last, RECEIVED)):
        require(pair.factory.read(node, "I") == (following,), "Preserve non-audio fragments")
    pair.call("lmp_audio_queued", FIRST, result=True)
    for address in (0, FIRST+144):
        require(not pair.call("lmp_audio_space", address, result=True), "Inactive link")
    available = pair.call("lmp_audio_space", FIRST, result=True)
    require(available > 2048, "Free RX space")
    for cpu in pair.both:
        cpu.write(radio_link("test"), "I", LINKS+320)
        cpu.write(radio_link("rx_pending"), "B", 1)
    for retry in range(12):
        size = pair.call("lmp_audio_space", FIRST, result=True)
        require(size == (0 if retry == 9 else available), "Occasional backpressure")
    for cpu in pair.both:
        cpu.write(radio_link("rx_pending"), "B", 0)
    pair.call("lmp_audio_space", FIRST, result=True)
    require(pair.factory.read(classic("rx_full"), "B") == (0,), "Refill clears the retry count")
    return pair.results()
