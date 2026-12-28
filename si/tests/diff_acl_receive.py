"""Reassemble Classic ACL fragments and check host and audio ownership."""

from struct import pack

from diff_discovery import DATA, READY, DiscoveryPort, intervals
from diff_link_control import ROLE
from diff_sniff import FIRST, LINKS, setup
from machine import require
from timers import HANDLER

WRITE = 0x1DF6540
TRANSPORT = 0x19200
PENDING = FIRST + 32
RECEIVED = LINKS + 232


def prepare(elf, app, port=DiscoveryPort):
    pair = setup(elf, app, port)
    for cpu in pair.both:
        cpu.write(PENDING, "II", PENDING, PENDING)
        cpu.write(0xE570, "I", TRANSPORT)
        cpu.write(TRANSPORT+24, "I", WRITE)
        cpu.hook(WRITE, lambda kind, ptr, length, _, m=cpu:
                 m.events.append((kind, ptr, m.load(ptr, length))))
        cpu.write(FIRST+140, "I", ROLE)
        cpu.hook(ROLE, lambda connection, ptr, request, _, m=cpu:
                 m.events.append((connection, ptr, m.read(request, "I"))) or 0)
    return pair


def enqueue(pair, llid, data, size=64, queue=RECEIVED):
    ptr = pair.call("receive_alloc", 0x1E1DE40, 0, size, result=True)
    require(ptr and len(data) <= size, "Receive allocation")
    for cpu in pair.both:
        cpu.write(ptr+8, "HB", len(data), llid)
        cpu.store(ptr+32, data)
    pair.call("receive_enqueue", 0x1E1DEA6, queue, ptr)
    return ptr


def receive(pair, *events):
    pair.call("lmp_receive", 0x1E1F1F6, FIRST, budget=50000)
    for cpu in pair.both:
        require(cpu.events == list(events), f"ACL events {cpu.events!r}")
        require(cpu.read(FIRST+8, "B") == (0,), "Receive complete")
        require(cpu.read(RECEIVED, "II") == (RECEIVED, RECEIVED), "Radio queue empty")


def delivery(ptr, data):
    return 2, ptr + 28, pack("<HH", 0x2008, len(data)) + data


def receive_handoff(pair):
    # Back the CPU callback window with a normal connection record. Swap
    # its radio link at the busy store, before the first queue is selected.
    address = 0x30000
    active = LINKS + 320
    queue = active + 232
    packets = [enqueue(pair, 3, data, queue=queue) for data in (b"\x02\0", b"\x06\0")]
    for cpu in pair.both:
        def observe(location, width, write, value, cpu=cpu):
            offset = location - address
            if not 0 <= offset <= 144 - width:
                return cpu.mmio(location, width, write, value)
            if write:
                cpu.store(FIRST+offset, value.to_bytes(width, "little"))
                if offset == 8 and value == 1:
                    cpu.write(FIRST+116, "I", active)
            else:
                return int.from_bytes(cpu.load(FIRST+offset, width), "little")

        def dispatch(connection, packet, command, _, cpu=cpu):
            cpu.events.append((connection, packet, cpu.call_stack-command,
                               cpu.read(command, "I")[0]))
            return 0

        cpu.cpu.set_mmio(observe)
        cpu.hook(ROLE, dispatch)
    pair.call("lmp_receive", 0x1E1F1F6, address, budget=50000)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        # Eleven saved words and one command word shared across the batch.
        require(cpu.events == [(address, ptr, 48, 0) for ptr in packets],
                f"Control packet dispatch {cpu.events}")
        require(cpu.read(FIRST+8, "B") == (0,) and cpu.read(queue, "II") == (queue, queue),
                "Busy cleared after draining the replacement link")
        cpu.write(FIRST+116, "I", LINKS)


def compare(elf, app):
    pair = prepare(elf, app)
    pair.call("lmp_receive", 0x1E1F1F6, 0)
    pair.call("radio_release_packet", 0x1E23830, 0)
    receive(pair)
    pair.call("classic_release_acl", 0x1E20B66, 0)
    for cpu in pair.both:
        require(cpu.read(0x11390, "B") == (0,), "No ACL buffer returned")
    data = pack("<HH", 16, 0x41) + bytes(range(16))
    for split in range(4, len(data)+1):
        first = enqueue(pair, 2, data[:split])
        if split < len(data):
            receive(pair)
            require(pair.factory.read(FIRST+28, "I") == (first,), "Partial packet retained")
            for i in range(split, len(data), 5):
                enqueue(pair, 1, data[i:i+5])
        receive(pair, delivery(first, data))
        require(pair.factory.read(FIRST+28, "I") == (0,), "Packet complete")
        pair.call("classic_release_acl", 0x1E20B66, first+28)
        for cpu in pair.both:
            require(cpu.read(0x11390, "B") == (1,), "Resume receive slot")
            cpu.write(0x11390, "B", 0)
    enqueue(pair, 1, b"orphan")
    enqueue(pair, 2, data[:-1])
    enqueue(pair, 1, b"excess")
    receive(pair)
    require(pair.factory.read(FIRST+28, "I") == (0,), "Dropped oversized continuation")
    enqueue(pair, 2, data[:4])
    control = enqueue(pair, 3, b"\x02\0")
    second = enqueue(pair, 2, data)
    receive(pair, (FIRST, control, (0,)), delivery(second, data))
    pair.call("radio_release_packet", 0x1E23830, second)
    receive_handoff(pair)
    timeout = pair.call("timer_add", 0x1E2ABB6, FIRST, HANDLER, 2000, result=True)
    require(timeout and intervals(pair) == [2000], "Initial connection timeout")
    for cpu in pair.both:
        cpu.write(FIRST+10, "H", timeout)
        cpu.write(LINKS+17, "B", 1)
    enqueue(pair, 2, data)
    receive(pair)
    require(intervals(pair) == [10000], "Discarded ACL data still refreshes the timeout")
    return pair.results()


def compare_queue(elf, app):
    pair = prepare(elf, app)
    for cpu in pair.both:
        cpu.write(FIRST+6, "B", 1)
        cpu.write(FIRST+14, "H", 0x41)
        cpu.write(FIRST+24, "I", READY)
    data = pack("<HH", 3, 0x41) + b"abc"
    audio = enqueue(pair, 2, data)
    receive(pair)
    require(pair.factory.read(PENDING, "II") == (audio, audio), "Audio packet retained")
    require(pair.factory.load(audio+12, 3) == b"\1\1\1", "Audio ownership")
    discard = enqueue(pair, 2, data, queue=PENDING)
    for cpu in pair.both:
        cpu.write(discard+11, "B", 1)
    first = enqueue(pair, 2, data, queue=PENDING)
    second = enqueue(pair, 2, data, queue=PENDING)
    for ptr in (first, second):
        pair.call("lmp_resume_acl", 0x1E1F1A2, FIRST)
        for cpu in pair.both:
            require(cpu.events == [(2, ptr+28, bytes(4)+data)], "One queued ACL per resume")
        pair.call("radio_release_packet", 0x1E23830, ptr)
    for cpu in pair.both:
        cpu.write(audio+11, "B", 1)
        cpu.write(DATA, "II", FIRST, 0xc35)
    pair.call("lmp_connection_command", 0x1E1FEF2, DATA)
    for cpu in pair.both:
        require(cpu.events == [(FIRST, 0, (0xc35,))], "Resume acknowledged without retransmission")
    require(pair.factory.read(PENDING, "II") == (PENDING, PENDING), "Pending queue drained")
    return pair.results()


def compare_audio(elf, app):
    from diff_radio_rx import setup

    pair = setup(elf, app)
    audio = pack("<HH", 310, 0x41) + b"music"
    control = pack("<HH", 4, 0x42) + b"data"
    for cpu in pair.both:
        cpu.write(FIRST+14, "HHH", 0x41, 100, 1)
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
        cpu.write(held+14, "B", 1)
        cpu.write(keep+14, "B", 2)
    for enabled, state, total in ((0, 0, 0), (1, 8, 0), (1, 0, 315)):
        for cpu in pair.both:
            cpu.write(FIRST+6, "B", enabled)
            cpu.write(FIRST+80, "I", state)
        size = pair.call("lmp_audio_queued", 0x1E1F840, FIRST, result=True)
        require(size == total, "Announced and retained audio bytes")
    pair.call("lmp_discard_audio", 0x1E1F7B6, FIRST)
    require(pair.factory.read(PENDING, "II") == (keep, keep), "Preserve host packets")
    for node, following in zip((RECEIVED, orphan, command, other, last),
                               (orphan, command, other, last, RECEIVED)):
        require(pair.factory.read(node, "I") == (following,), "Preserve non-audio fragments")
    pair.call("lmp_audio_queued", 0x1E1F840, FIRST, result=True)
    for address in (0, FIRST+144):
        require(not pair.call("lmp_audio_space", 0x1E1F8B8, address, result=True), "Inactive link")
    available = pair.call("lmp_audio_space", 0x1E1F8B8, FIRST, result=True)
    require(available > 2048, "Free RX space")
    for cpu in pair.both:
        cpu.write(LINKS+276, "I", LINKS+320)
        cpu.write(LINKS+25, "B", 1)
    for retry in range(12):
        size = pair.call("lmp_audio_space", 0x1E1F8B8, FIRST, result=True)
        require(size == (0 if retry == 9 else available), "Occasional backpressure")
    for cpu in pair.both:
        cpu.write(LINKS+25, "B", 0)
    pair.call("lmp_audio_space", 0x1E1F8B8, FIRST, result=True)
    require(pair.factory.read(FIRST+7, "B") == (0,), "Refill clears the retry count")
    return pair.results()
