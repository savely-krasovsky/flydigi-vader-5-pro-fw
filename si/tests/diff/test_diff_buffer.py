"""Compare all bytes in a controller pool, including old free-list links."""

import random

from addresses import at, field, size
from baseband import transmit_bits
from kernel import LOCK_DEPTH, SCHEDULER_WINDOWS, seed_scheduler
from machine import Machine, require
from test_diff_kernel import KernelPair

# Exercise the generic allocators at the same scratch address so that even
# leftover bytes of partially overwritten links must agree. The bulk tests
# below exercise the real controller pools.
POOL = 0x19000
HEADER = size("BufferPool") + size("Buffer")
FREE = field("BufferPool.available.next")
FREE_SIZE = field("FreeBlock.size")
QUEUE = field("TransmitPacket.queue")
LIST = 0x18000


class ObservedPool(Machine):
    # Back a pool in the emulator's callback window with ordinary pool RAM.
    # Reads of the free-list sentinel leave no change to compare afterwards.
    start = 0x30000
    size = 128

    def mmio(self, address, width, write, value):
        offset = address - self.start
        require(0 <= offset <= self.size - width, "Pool access outside test window")
        if write:
            self.store(POOL + offset, value.to_bytes(width, "little"))
        else:
            if offset == field("BufferPool.lock"):
                self.events.append(width)
            return int.from_bytes(self.load(POOL + offset, width), "little")


def test_buffer(elf, app):
    pair = KernelPair(elf, app, ((POOL - 4, 4112),), model=ObservedPool)
    # An exact fit empties the list. A split leaves a free successor.
    # Both releases read the zero lock word as the predecessor's size.
    for length in (56, 4):
        pool = pair.call("lbuf_init", ObservedPool.start, ObservedPool.size, 4, 0,
                         result=True)
        packet = pair.call("lbuf_alloc", pool, length, result=True)
        require(packet == pool + HEADER, "First pool allocation")
        pair.call("lbuf_free", packet)
        for machine in pair.both:
            require(machine.events == [4], f"Sentinel reads {machine.events}")
        require(pair.factory.read(POOL + size("BufferPool") + FREE_SIZE, "I") == (84,),
                "Contiguous pool restored")

    rng = random.Random(0x2AC18)
    pair.call("lbuf_free_check", 0, 0)
    pair.call("lbuf_free", 0)
    for shift in range(4):
        for capacity in (128, 512, 4096):
            data = rng.randbytes(4112)
            for machine in pair.both:
                machine.store(POOL - 4, data)
            pool = pair.call("lbuf_init", POOL + shift, capacity, 4, 0, result=True)
            live = []
            for _ in range(160):
                if live and rng.randrange(3):
                    ptr = rng.choice(live)
                    op = rng.randrange(6)
                    if op < 2:
                        pair.call("lbuf_free", ptr)
                        live.remove(ptr)
                    elif op == 2:
                        pair.call("lbuf_free_check", ptr, 0)
                    elif op == 3:
                        pair.call("lbuf_push", ptr, 1)
                    elif op == 4:
                        pair.call("lbuf_pop", pool, 1, result=True)
                    else:
                        span = pair.call("lbuf_real_size", ptr, result=True)
                        pair.call("lbuf_realloc", ptr, rng.randrange(span + 1 - size("Buffer")))
                else:
                    length = rng.choice((0, 1, 4, 7, 10, 24, 61, 113, 256, 4100))
                    ptr = pair.call("lbuf_alloc", pool, length, result=True)
                    if ptr:
                        require(ptr % 4 == 0 and ptr not in live, "Pool overlap or alignment")
                        contents = rng.randbytes(length)
                        for machine in pair.both:
                            machine.store(ptr, contents)
                        live.append(ptr)
                pair.call("lbuf_free_space", pool, result=True)
            for ptr in live:
                pair.call("lbuf_free", ptr)
            maximum = pair.call("lbuf_free_space", pool, result=True)
            require(maximum == (POOL + shift + capacity - pool - HEADER) & ~3, "Lost buffers")

    # A stale capacity puts the free block just outside the declared
    # pool. The trigger resumes the list scan in the emulator. A request
    # too large for the actual block must leave the list untouched.
    pool = pair.call("lbuf_init", POOL, 256, 4, 0, result=True)
    for cpu in pair.both:
        cpu.write(pool + field("BufferPool.size"), "I", 40)
    before = pair.factory.load(pool, 256)
    require(not pair.call("lbuf_alloc", pool, 256, result=True),
            "Unexpected allocation after debugger trigger")
    require(pair.factory.load(pool, 256) == before, "Damaged pool changed on failed allocation")

    # When the free list is inconsistent the BR23 signals a debugger
    # trigger. The emulator resumes at the next instruction. Neither a
    # bad successor nor an overlapping block may absorb the freed packet.
    for fault in ("head", "past", "overlap"):
        pool = pair.call("lbuf_init", POOL, 256, 4, 0, result=True)
        first = pair.call("lbuf_alloc", pool, 32, result=True)
        packet = pair.call("lbuf_alloc", pool, 32, result=True)
        require(first == pool + HEADER and packet == first + 32 + size("Buffer"),
                "Adjacent pool allocations")
        pair.call("lbuf_free", first)
        block = first - size("Buffer")
        for cpu in pair.both:
            if fault == "overlap":
                cpu.write(block + FREE_SIZE, "I", 64)
            else:
                cpu.write(pool + FREE, "I", pool if fault == "head" else pool+260)
        before = pair.factory.load(pool, packet - size("Buffer") - pool)
        pair.call("lbuf_free", packet)
        require(pair.factory.load(pool, len(before)) == before, f"Changed free list after {fault}")
        require(pair.factory.read(packet - size("Buffer"), "I") == (0x01234567,),
                "Released buffer marker")
    return pair.results()


def test_bulk(elf, app):
    class BulkPair(KernelPair):
        def check(self, name):
            super().check(name)
            self.compare_pool(name, at("acl_tx_pool"), size("acl_tx_pool"), retained=transmit_bits)
            self.compare_pool(name, at("acl_rx_pool"), size("acl_rx_pool"))

    pair = BulkPair(elf, app, ((at("acl_rx_quotas"), 8), (at("acl_tx_ready"), 80),
                               (LIST, 8), *SCHEDULER_WINDOWS))
    rng = random.Random(0x1E1F90C)
    data = rng.randbytes(15360)
    for machine in pair.both:
        seed_scheduler(machine)
        machine.store(at("acl_tx_pool"), data)
        machine.write(LIST, "II", LIST, LIST)
    pair.call("bulk_start")
    for length in (0, 1, 3, 4, 5, 30, 31, 32, 33, 513, 8192, 12288):
        slots = pair.call("receive_capacity", length, result=True)
        stride = (size("Buffer") + length + 3) & ~3
        require(slots == (12288 - size("BufferPool")) // stride, "Empty receive pool capacity")
    # A full RX pool rejects a second connection without charging its
    # quota. The last free block includes the packet's own pool header.
    payload = 12288 - HEADER - size("ReceivePacket")
    packet = pair.call("receive_alloc", 0, payload, result=True)
    require(packet == at("acl_rx_pool") + HEADER, "Maximum receive packet")
    require(pair.call("receive_alloc", 1, 1, result=True) == 0,
            "Exhausted receive pool")
    require(pair.factory.read(at("acl_rx_quotas", "[1].used"), "h") == (0,),
            "Failed allocation charged to link")
    pair.call("receive_release", packet)
    require(pair.call("receive_available", 1, payload, result=True) == payload,
            "Receive capacity restored")
    for kind in ("bt", "lmp"):
        for length in (0, 1, 10, 28, 272, 4096, 16384):
            data = pair.call(kind+"_malloc", length, result=True, budget=20000)
            pair.call(kind+"_free", data)
    # Releasing a queued packet must repair both neighbouring links.
    packets = [pair.call("transmit_alloc", 64, result=True) for _ in range(3)]
    for packet in packets:
        pair.call("list_link_tail", packet + QUEUE, LIST, stage="radio_queue_add")
    first, middle, last = packets
    pair.call("transmit_release", middle)
    require(pair.factory.read(first + QUEUE, "II") == (last + QUEUE, LIST), "Next TX packet")
    require(pair.factory.read(last + QUEUE, "II") == (LIST, first + QUEUE), "Previous TX packet")
    pair.call("transmit_release", first)
    pair.call("transmit_release", last)
    require(pair.factory.read(LIST, "II") == (LIST, LIST), "Empty TX queue")
    for _ in range(12):
        tx = [pair.call("transmit_alloc", length, result=True)
              for length in (0, 17, 33, 200, 380, 1024)]
        pair.call("transmit_shrink", tx[-1], 9)
        rng.shuffle(tx)
        for ptr in tx:
            pair.call("transmit_release", ptr)
    for left, right in ((1, 5), (25, 33), (50, 100), (0, 0)):
        pair.call("receive_limit", 0, left)
        pair.call("receive_limit", 1, right)
        packets = []
        for i in range(32):
            length = rng.choice((1, 32, 64, 80, 160, 256, 512, 1024))
            pair.call("receive_capacity", length + size("ReceivePacket"), result=True)
            pair.call("receive_available", i % 2, length, result=True)
            ptr = pair.call("receive_alloc", i % 2, length, result=True)
            if ptr:
                packets.append(ptr)
                pair.call("receive_enqueue", LIST, ptr)
        for machine in pair.both:
            machine.write(LIST, "II", LIST, LIST)
        rng.shuffle(packets)
        for ptr in packets:
            pair.call("receive_release", ptr)

    # A completed transmission can free the pool just as allocation
    # starts waiting. Capture a real release and replay its RAM effects
    # at entry to the semaphore wait, letting the kernel consume the post.
    pool, ready = at("acl_tx_pool"), at("acl_tx_ready")
    pair.call("bulk_start")
    full = pair.call("transmit_alloc", 2976, result=True)
    require(full == pool + HEADER, "Maximum transmit packet")
    pair.call("transmit_release", full)
    for cpu in pair.both:
        def complete(address, ticks, *_, m=cpu, released=cpu.load(pool, 3072),
                     sem=cpu.load(ready, size("Queue"))):
            m.events.append((address, ticks))
            m.store(pool, released)
            m.store(ready, sem)

        cpu.observe_call("os_sem_pend", complete)
    pair.call("bulk_start")
    require(pair.call("transmit_alloc", 2976, result=True) == full, "Fill TX pool")
    retry = pair.call("transmit_alloc", 17, result=True)
    for cpu in pair.both:
        require(cpu.events == [(cpu.at(ready), 0)], "Wait for the first TX release")
        require(cpu.read(ready + field("Queue.count"), "I") == (0,), "Consumed one TX completion")
        require(retry == full and cpu.read(retry + QUEUE, "II") == (cpu.at(retry) + QUEUE,)*2,
                "Reused the full TX block as an unqueued packet")
    return pair.results()


def free_length(pool):
    """Where the only free packet of an empty pool has its length."""
    return pool + size("PacketPool") + field("FreePacket.length")


def test_packets(elf, app):
    """Compare guards, the queue, free extents and their unused tail bytes."""
    start = POOL
    pair = KernelPair(elf, app, ((start-16, 2080),))
    rng = random.Random(0x1E0ED9E)
    for capacity in (96, 128, 256, 512, 1024, 2048):
        for offset in range(4):
            contents = rng.randbytes(2080)
            for machine in pair.both:
                machine.store(start-16, contents)
            pool = pair.call("packet_pool_init", start+offset, capacity, result=True)
            require(pool % 4 == 0, "Packet pool alignment")
            live, pending = [], []
            pair.call("packet_release", 0)
            for _ in range(100):
                action = rng.randrange(10)
                if action < 4 or not live:
                    length = rng.choice((0, 1, 2, 3, 9, 16, 24, 36, 68, 127, 256, 512, capacity))
                    block = pair.call("packet_alloc", pool, length, result=True)
                    if block:
                        live.append(block)
                        data = rng.randbytes(length)
                        for machine in pair.both:
                            if length:
                                machine.store(block, data)
                elif action < 6:
                    packet = rng.choice(live)
                    pair.call("packet_push", packet)
                    if packet not in pending:
                        pending.append(packet)
                elif action == 6:
                    pair.call("packet_pop", pool, result=True)
                elif action < 9:
                    packet = live.pop(rng.randrange(len(live)))
                    pair.call("packet_release", packet)
                    if packet in pending:
                        pending.remove(packet)
                else:
                    pair.call("packet_pool_clear", pool)
                    live = [p for p in live if p not in pending]
                    pending.clear()
                empty = pair.call("packet_pool_empty", pool, result=True)
                require(bool(empty) == (not pending), "Controller queue state")
            for packet in live:
                pair.call("packet_release", packet)
            room = (capacity - (pool - start - offset) - size("PacketPool")
                    - size("FreePacket"))
            require(pair.factory.read(free_length(pool), "H") == (room,), "Packet coalescing")

    # A 128-byte pool has 92 bytes after the pool and free block headers.
    # Leaving 20 bytes is insufficient for another packet. Leaving 24
    # bytes permits exactly one more packet with an empty payload.
    for length, split in ((44, True), (45, False), (48, False)):
        pool = pair.call("packet_pool_init", start, 128, result=True)
        first = pair.call("packet_alloc", pool, length, result=True)
        tail = pair.call("packet_alloc", pool, 0, result=True)
        require(first == start + size("PacketPool") + size("Packet") and bool(tail) == split,
                "Packet split threshold")
        if split:
            require(tail == first + 44 + size("Packet"), "Free tail location")
            pair.call("packet_release", tail)
        pair.call("packet_release", first)
        require(pair.factory.read(free_length(pool), "H") == (92,), "Rejoined packet span")

    # Simulate an incorrect free extent reaching one word into the
    # next packet. Release must keep the old list and return unlocked.
    pool = pair.call("packet_pool_init", start, 256, result=True)
    first = pair.call("packet_alloc", pool, 16, result=True)
    second = pair.call("packet_alloc", pool, 16, result=True)
    require(second == first + 16 + size("Packet"), "Adjacent controller packets")
    pair.call("packet_release", first)
    for cpu in pair.both:
        cpu.write(first - size("Packet") + field("FreePacket.length"), "H", 44)
    before = pair.factory.load(pool, second - size("Packet") - pool)
    pair.call("packet_release", second)
    require(pair.factory.load(pool, len(before)) == before and
            pair.factory.read(second - size("Packet"), "I") == (0xA5A5A5A5,) and
            pair.factory.read(LOCK_DEPTH, "I") == (0,), "Overlapping free extent")
    counts, coverage = pair.results()

    # Lose one guard word on an otherwise live packet. Release must
    # stop with both the critical section and assertion locks held.
    for guard in (field("Packet.guard"), field("Packet.end_guard")):
        pair = KernelPair(elf, app, ((start, 128),))
        pool = pair.call("packet_pool_init", start, 128, result=True)
        packet = pair.call("packet_alloc", pool, 16, result=True)
        for cpu in pair.both:
            def asserting(*_, machine=cpu):
                machine.terminated = True

            cpu.write(packet - size("Packet") + guard, "I", 0)
            cpu.cpu.set_reg("icfg", 0x300)
            cpu.observe_call("cpu_assert_debug", asserting)
        before = pair.factory.load(pool, 128)
        pair.call("packet_release", packet)
        for cpu in pair.both:
            require(cpu.terminated and cpu.read(LOCK_DEPTH, "I") == (2,) and
                    cpu.cpu.get_reg("icfg") == 0x100, "Packet release assertion")
            require(cpu.load(pool, 128) == before, "Released a damaged packet")
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)
    return counts, coverage
