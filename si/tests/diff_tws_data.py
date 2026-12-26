"""TWS data callbacks with real BR/EDR pools, receive queues and slot timers."""

from struct import pack

from board import CONTROLLER
from diff_acl_receive import RECEIVED, enqueue
from diff_radio_rx import notification
from diff_sniff import FIRST, LINKS
from diff_tws import DATA, OUTPUT, PENDING, tws_setup
from machine import require

STATE = CONTROLLER + 1968
AUDIO = 0x40


def setup(elf, app):
    pair = tws_setup(elf, app)
    pair.windows += ((STATE, 76),)
    for cpu in pair.both:
        cpu.write(STATE, "B", 1)
        cpu.write(FIRST+14, "HH", AUDIO, 120)
        cpu.write(LINKS+276, "I", LINKS+320)
    return pair


def pending(pair, clock, seq, flags=0, channel=AUDIO, size=12, kind=2, payload=b""):
    data = pack("<HH", size, channel) + payload
    ptr = enqueue(pair, kind, data, max(len(data), 64), PENDING)
    for cpu in pair.both:
        cpu.write(ptr+16, "B3xII", flags, clock, seq)
    return ptr


def build(pair):
    return pair.call("tws_data_build", 0x1E28B46, FIRST, OUTPUT, 0, result=True, budget=50000)


def exchange(pair, length, output=OUTPUT):
    return pair.call("tws_data_exchange", 0x1E28D50, FIRST, DATA, length, output,
                     result=True, budget=30000)


def compare_requests(elf, app):
    pair = setup(elf, app)
    for count in (0, 1, 3, 11, 12, 255):
        for cpu in pair.both:
            cpu.write(STATE+2, "B", count)
            cpu.write(STATE+16, "12I", *range(1, 13))
            cpu.write(STATE+68, "I", 0x11223344)
            cpu.store(OUTPUT, b"\x5a"*128)
        size = build(pair)
        expected = pack("<I", 0x11223344)
        if count:
            expected += pack("<BB2s", 1, count, b"ZZ")
            if count < 12:
                expected += pack(f"<{count}I", *range(1, count+1))
        require(size == len(expected) and pair.factory.load(OUTPUT, size) == expected,
                f"Request with {count} missing clocks")
    for cpu in pair.both:
        cpu.write(STATE, "B", 0)
    require(not build(pair), "Channel off")

    pending(pair, 100, 1, 1)
    remaining = pending(pair, 200, 2, 1, AUDIO+1)
    pending(pair, 300, 3)
    pending(pair, 400, 4)
    for cpu in pair.both:
        cpu.write(STATE+3, "B", 2)
        cpu.write(STATE+6, "HII", 9, 300, 400)
        cpu.write(STATE+64, "I", 123)
        cpu.write(DATA, "IBB2xI", 0, 1, 1, 100)
        cpu.store(OUTPUT, bytes(128))
    require(not exchange(pair, 12, 0), "No response buffer")
    require(exchange(pair, 12) == 20, "Two clocks discarded and one acknowledged")
    require(pair.factory.read(OUTPUT, "BBHIIII") ==
            (1, 1, 9, 123, 4, 200, 2), "Pending clock and sequence")
    require(pair.factory.read(PENDING, "II") == (remaining, remaining), "Discarded frames")
    for cpu in pair.both:
        cpu.write(DATA, "I", 2)
        cpu.write(LINKS+25, "B", 1)
    require(exchange(pair, 4) == 8 and not pair.factory.read(OUTPUT+1, "B")[0], "Busy peer")
    pending(pair, 500, 3)
    require(exchange(pair, 4) == 20, "Return new sequence")
    for cpu in pair.both:
        cpu.write(DATA, "IBB", 0, 1, 255)
    require(exchange(pair, 8) == 20, "Flush audio only")
    require(pair.factory.read(OUTPUT+12, "I") == (200,), "Keep other channels")
    return pair.results()


def compare_recovery(elf, app):
    pair = setup(elf, app)
    for cpu in pair.both:
        cpu.write(FIRST+6, "B", 1)
    build(pair)
    ready = pending(pair, 10, 1, size=5120)
    other = pending(pair, 20, 2, channel=AUDIO+1)
    control = pending(pair, 30, 3, kind=3)
    pending(pair, 0, 4, kind=3)
    pending(pair, 50, 5, kind=1)
    for cpu in pair.both:
        cpu.write(FIRST+16, "H", 0x4000)
    for count in range(1, 9):
        build(pair)
        require(pair.factory.read(STATE+4, "B") == (count,), "Consecutive stalls")
    require(pair.factory.read(STATE+5, "B") == (2,), "Await audio refill")
    require(pair.factory.read(OUTPUT+5, "B") == (255,), "Flush request")
    require(pair.factory.read(PENDING, "II") == (other, control), "Keep non-audio data")
    notification(pair)
    build(pair)
    for cpu in pair.both:
        cpu.write(CONTROLLER+3147, "B", 2)
    pending(pair, 60, 6, size=4096)
    build(pair)
    notification(pair)
    require(pair.factory.read(STATE+4, "BB") == (8, 2), "Refill restores window")
    require(pair.factory.read(RECEIVED, "I") == (ready,), "Returned to ACL queue")
    for _ in range(8):
        build(pair)
    require(pair.factory.read(STATE+4, "BB") == (0, 0), "End audio recovery")
    build(pair)
    return pair.results()
