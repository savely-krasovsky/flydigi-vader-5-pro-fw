"""Run the BR23 circular buffer in the emulator with real interrupt locks."""

import pytest

from events import CURRENT, EVENT_SIZE, QUEUE, RING_SIZE
from kernel import LOCK_DEPTH

GUARD = bytes([0xA5]) * 8
RING = QUEUE + 64
SOURCE = RING + RING_SIZE + 16
CAPACITY = RING_SIZE // EVENT_SIZE


@pytest.fixture
def ring(si):
    def unlocking(*_):
        assert si.read(LOCK_DEPTH, "I")[0] > 0

    si.observe_call("local_irq_enable", unlocking)
    si.store(RING - len(GUARD), GUARD + bytes([0xA5]) * RING_SIZE + GUARD)
    si.call("cbuf_init", QUEUE, RING, RING_SIZE)
    assert si.read(QUEUE, "9I") == (RING, RING + RING_SIZE, RING, RING, RING, 0, 0, RING_SIZE, 0)
    yield si
    assert si.read(LOCK_DEPTH, "I") == (0,)
    assert si.load(RING - len(GUARD), len(GUARD)) == GUARD
    assert si.load(RING + RING_SIZE, len(GUARD)) == GUARD


def numbered(number):
    return bytes((number + 7 * i) & 255 for i in range(EVENT_SIZE))


def put(ring, number, depth=0):
    ring.store(SOURCE, numbered(number))
    assert ring.call("cbuf_write", QUEUE, SOURCE, EVENT_SIZE) == EVENT_SIZE
    assert ring.read(LOCK_DEPTH, "I") == (depth,)


def take(ring, number, depth=0):
    assert ring.call("cbuf_read", QUEUE, CURRENT, EVENT_SIZE) == EVENT_SIZE
    assert ring.load(CURRENT, EVENT_SIZE) == numbered(number)
    assert ring.read(LOCK_DEPTH, "I") == (depth,)


def test_empty(ring):
    ring.store(CURRENT, numbered(1))
    assert ring.call("cbuf_read", QUEUE, CURRENT, EVENT_SIZE) == 0
    assert ring.load(CURRENT, EVENT_SIZE) == bytes(EVENT_SIZE)
    assert ring.call("cbuf_read", 0, CURRENT, EVENT_SIZE) == 0
    assert ring.call("cbuf_write", 0, SOURCE, EVENT_SIZE) == 0


def test_full(ring):
    for i in range(CAPACITY):
        put(ring, i)
    ring.store(SOURCE, numbered(99))
    assert ring.call("cbuf_write", QUEUE, SOURCE, EVENT_SIZE) == 0
    assert ring.read(LOCK_DEPTH, "I") == (0,)
    for i in range(CAPACITY):
        take(ring, i)
    assert ring.call("cbuf_read", QUEUE, CURRENT, EVENT_SIZE) == 0


def test_nested_lock(ring):
    ring.cpu.set_reg("icfg", 0x300)
    ring.call("local_irq_disable")
    put(ring, 1, depth=1)
    take(ring, 1, depth=1)
    assert ring.cpu.get_reg("icfg") == 0x100
    ring.call("local_irq_enable")
    assert ring.cpu.get_reg("icfg") == 0x300


def test_wrapping(ring):
    # A 20-byte event and a 256-byte ring meet at every word offset.
    written = read = 0
    for turn in range(3 * RING_SIZE):
        for _ in range(1 + turn % CAPACITY):
            put(ring, written)
            written += 1
        while read < written:
            take(ring, read)
            read += 1
