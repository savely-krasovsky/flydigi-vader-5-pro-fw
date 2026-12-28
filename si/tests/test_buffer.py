"""Variable-length packets in the controller pool."""

import pytest

from addresses import at
from kernel import seed_scheduler
from machine import RETURN

POOL = at("acl_rx_pool")


@pytest.fixture
def buffers(si):
    si.call("buffer_init", POOL, 512)
    return si


@pytest.fixture
def bulk(si):
    seed_scheduler(si)
    si.call("bulk_start")
    return si


@pytest.fixture
def pool(si):
    return si.call("packet_pool_init", at("command_memory"), 512)


def test_channel(buffers):
    call = buffers.call
    first = call("buffer_alloc", POOL, 10)
    second = call("buffer_alloc", POOL, 24)
    assert call("buffer_size", first) == 40
    for ptr in (first, first, second):
        call("buffer_push", ptr)
    assert call("buffer_pop", POOL) == first
    assert call("buffer_pop", POOL) == second
    assert call("buffer_pop", POOL) == 0
    # Reading a packet keeps its place until release.
    call("buffer_push", second)
    call("buffer_push", first)
    assert call("buffer_pop", POOL) == first
    call("buffer_release", first)
    call("buffer_release", second)
    assert call("buffer_pop", POOL) == 0
    assert call("buffer_largest", POOL) == 440


def test_alignment_and_split_threshold(buffers):
    call = buffers.call
    pool = call("buffer_init", POOL + 1, 256)
    assert pool == POOL + 4
    assert call("buffer_largest", pool) == 180
    packet = call("buffer_alloc", pool, 100)
    assert packet == pool + 72
    # A 24-byte tail cannot hold a second packet header. At 28
    # bytes it can be returned and merged with the next free block.
    call("buffer_shrink", packet, 73)
    assert call("buffer_size", packet) == 128
    call("buffer_shrink", packet, 72)
    assert call("buffer_size", packet) == 100
    assert call("buffer_largest", pool) == 80
    call("buffer_release", packet)
    assert call("buffer_largest", pool) == 180


def test_tail_and_wrap(buffers):
    call = buffers.call
    assert call("receive_capacity", 100) == 3
    first, second = (call("buffer_alloc", POOL, 100) for _ in range(2))
    call("buffer_release", first)
    third = call("buffer_alloc", POOL, 100)
    assert third > second
    fourth = call("buffer_alloc", POOL, 100)
    assert first == fourth
    call("buffer_shrink", third, 4)
    assert call("buffer_size", third) == 32
    assert call("buffer_largest", POOL) == 152


def test_small_tail(buffers):
    call = buffers.call
    # A remainder exactly the size of a free-list node is absorbed.
    first = call("buffer_alloc", POOL, 428)
    assert call("buffer_size", first) == 468
    assert call("buffer_alloc", POOL, 1) == 0
    call("buffer_release", first)
    assert call("buffer_largest", POOL) == 440


def test_quota(bulk):
    call = bulk.call
    call("receive_limit", 0, 1)
    assert call("receive_available", 0, 100) == 0
    packet = call("receive_alloc", 0, 100)
    assert bulk.read(at("acl_rx_quotas"), "BxH") == (1, 160)
    assert call("receive_alloc", 0, 1) == 0
    assert call("receive_alloc", 1, 1)
    call("receive_release", packet)
    assert bulk.read(at("acl_rx_quotas"), "BxH") == (1, 0)


def test_full_tx_pool(bulk):
    call = bulk.call
    packet = call("transmit_alloc", 2976)
    assert packet == at("acl_tx_pool") + 72
    assert call("bt_malloc", 1) == 0
    assert call("lmp_malloc", 272) >= POOL
    cpu = bulk.cpu
    wait = bulk.symbols["semaphore_wait"]
    targets = (wait, wait + 0x2000000) if wait < 0x30000 else (wait,)
    for target in targets:
        cpu.add_breakpoint(target)
    cpu.pc = bulk.symbols["transmit_alloc"]
    cpu.set_reg("rets", RETURN)
    cpu.set_reg(0, 17)
    assert bulk.resume(cpu.pc, 5000, targets) in targets
    assert tuple(cpu.r[:2]) == (at("acl_tx_ready"), 0)


def test_claim_and_requeue(si, pool):
    call = si.call
    first = call("packet_alloc", pool, 3)
    second = call("packet_alloc", pool, 9)
    for packet in (first, second):
        call("packet_push", packet)
    assert call("packet_pop", pool) == first
    assert call("packet_pop", pool) == second
    assert call("packet_pop", pool) == 0
    assert not call("packet_pool_empty", pool)
    call("packet_push", first)
    assert call("packet_pop", pool) == first
    assert call("packet_pop", pool) == 0
    call("packet_pool_clear", pool)
    assert call("packet_pool_empty", pool)
    assert call("packet_alloc", pool, 452) == first


def test_fragmentation(si, pool):
    call = si.call
    a, b, c = (call("packet_alloc", pool, 100) for _ in range(3))
    call("packet_release", b)
    assert not call("packet_alloc", pool, 101)
    assert call("packet_alloc", pool, 99) == b
    for packet in (a, c, b):
        call("packet_release", packet)
    assert not call("packet_alloc", pool, 453)
    assert call("packet_alloc", pool, 452) == a
