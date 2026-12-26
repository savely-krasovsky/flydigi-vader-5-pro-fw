"""System events from interrupt producers to the consumer's shared record."""

from collections import deque
from struct import pack

from diff_tasks import NAME, boot
from events import CURRENT, DISPATCHER
from machine import require

READY = NAME+56
EVENT = NAME+144


def setup(elf, app):
    pair = boot(elf, app)
    pair.windows += ((DISPATCHER, 36), (CURRENT, 20))
    return pair


def post(pair, data):
    for cpu in pair.both:
        cpu.store(EVENT, data)
    pair.call("event_post", 0x1E2A1F8, EVENT, budget=30000)


def read(pair, queue, expected):
    size = pair.call("event_dequeue", 0x1E2A4C4, queue, result=True)
    require(size == len(expected), "Event size")
    require(pair.factory.load(CURRENT, 20) == expected.ljust(20, b"\0"), "Delivered event")


def compare(elf, app):
    pair = setup(elf, app)
    pair.call("event_dequeue", 0x1E2A4C4, 0, result=True)
    pair.call("event_enqueue", 0x1E2A45E, 0, EVENT, result=True)
    pair.call("semaphore_create", 0x2424, READY, 0)
    for cpu in pair.both:
        cpu.write(DISPATCHER+20, "I", READY)
    expected = deque()
    calls = 0
    for i in range(100):
        message = pack("<B3xIIII", 4, 0x43484700, i, 2*i, i+100)
        post(pair, message)
        if not i:
            queue, = pair.factory.read(DISPATCHER+16, "I")
            require(queue, "First event allocates ring")
            pair.windows += ((queue, 292),)
            pair.check("New queue")
        calls += 1
        if len(expected) < 12:
            expected.append(message)
        require(pair.factory.read(READY+56, "I") == (calls,), "Wake even on overflow")
        if i % 4 == 3 and i >= 15:
            for _ in range(3):
                read(pair, queue, expected.popleft())
    while expected:
        read(pair, queue, expected.popleft())
    read(pair, queue, b"")
    return pair.results()


def compare_keys(elf, app):
    pair = setup(elf, app)
    pair.call("event_queue_create", 0x1E2A0C2, result=True, budget=30000)
    queue, = pair.factory.read(DISPATCHER+16, "I")
    pair.windows += ((queue, 292),)
    for enabled, active in ((1, 0), (0, 1), (0, 0)):
        for cpu in pair.both:
            cpu.write(DISPATCHER+3, "BBB", enabled, active, 255)
        for action, key, skip in ((1, 3, True), (2, 3, True), (2, 5, False),
                                  (0, 3, False), (1, 7, True), (3, 7, False)):
            msg = pack("<B7xBBB9x", 1, 0, action, key)
            post(pair, msg)
            read(pair, queue, b"" if skip and (enabled or active) else msg)
    return pair.results()
