"""Reassemble Classic ACL fragments and check host and audio ownership."""

from struct import pack

from diff_discovery import READY
from diff_link_control import ROLE
from diff_sniff import FIRST, LINKS, setup
from machine import require

WRITE = 0x1DF6540
TRANSPORT = 0x19200
PENDING = FIRST + 32
RECEIVED = LINKS + 232


def prepare(elf, app):
    pair = setup(elf, app)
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
    for cpu in pair.both:
        cpu.write(LINKS+17, "B", 1)
    enqueue(pair, 2, data)
    receive(pair)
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
    pair.call("lmp_resume_acl", 0x1E1F1A2, FIRST)
    require(pair.factory.read(PENDING, "II") == (PENDING, PENDING), "Pending queue drained")
    return pair.results()
