"""Compare all bytes in a controller pool, including old free-list links."""

import random

from diff_kernel import KernelPair
from machine import Machine, require

POOL = 0xB55C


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
            if offset == 20:
                self.events.append(width)
            return int.from_bytes(self.load(POOL + offset, width), "little")


def compare(elf, app):
    pair = KernelPair(elf, app, ((POOL - 4, 4112),), model=ObservedPool)
    # An exact fit empties the list. A split leaves a free successor.
    # Both releases read the zero lock word as the predecessor's size.
    for length in (56, 4):
        pool = pair.call("buffer_init", 0x1E2AFD6, ObservedPool.start, ObservedPool.size,
                         result=True)
        packet = pair.call("buffer_alloc", 0x1E2AC18, pool, length, result=True)
        require(packet == pool + 72, "First pool allocation")
        pair.call("buffer_release", 0x1E2AD56, packet)
        for machine in pair.both:
            require(machine.events == [4], f"Sentinel reads {machine.events}")
        require(pair.factory.read(POOL + 52, "I") == (84,), "Contiguous pool restored")

    rng = random.Random(0x2AC18)
    pair.call("buffer_check", 0x1E2AD0C, 0)
    pair.call("buffer_release", 0x1E2AD56, 0)
    for shift in range(4):
        for capacity in (128, 512, 4096):
            data = rng.randbytes(4112)
            for machine in pair.both:
                machine.store(POOL - 4, data)
            pool = pair.call("buffer_init", 0x1E2AFD6, POOL + shift, capacity, result=True)
            live = []
            for _ in range(160):
                if live and rng.randrange(3):
                    ptr = rng.choice(live)
                    op = rng.randrange(6)
                    if op < 2:
                        pair.call("buffer_release", 0x1E2AD56, ptr)
                        live.remove(ptr)
                    elif op == 2:
                        pair.call("buffer_check", 0x1E2AD0C, ptr)
                    elif op == 3:
                        pair.call("buffer_push", 0x1E2B038, ptr)
                    elif op == 4:
                        pair.call("buffer_pop", 0x1E2B12A, pool, result=True)
                    else:
                        span = pair.call("buffer_size", 0x1E2AE58, ptr, result=True)
                        pair.call("buffer_shrink", 0x1E2AEB6, ptr, rng.randrange(span - 27))
                else:
                    size = rng.choice((0, 1, 4, 7, 10, 24, 61, 113, 256, 4100))
                    ptr = pair.call("buffer_alloc", 0x1E2AC18, pool, size, result=True)
                    if ptr:
                        require(ptr % 4 == 0 and ptr not in live, "Pool overlap or alignment")
                        contents = rng.randbytes(size)
                        for machine in pair.both:
                            machine.store(ptr, contents)
                        live.append(ptr)
                pair.call("buffer_largest", 0x1E2AF84, pool, result=True)
            for ptr in live:
                pair.call("buffer_release", 0x1E2AD56, ptr)
            maximum = pair.call("buffer_largest", 0x1E2AF84, pool, result=True)
            require(maximum == (POOL + shift + capacity - pool - 72) & ~3, "Lost buffers")

    # A stale capacity puts the free block just outside the declared
    # pool. The trigger resumes the list scan in the emulator. A request
    # too large for the actual block must leave the list untouched.
    pool = pair.call("buffer_init", 0x1E2AFD6, POOL, 256, result=True)
    for cpu in pair.both:
        cpu.write(pool+28, "I", 40)
    before = pair.factory.load(pool, 256)
    require(not pair.call("buffer_alloc", 0x1E2AC18, pool, 256, result=True),
            "Unexpected allocation after debugger trigger")
    require(pair.factory.load(pool, 256) == before, "Damaged pool changed on failed allocation")

    # When the free list is inconsistent the BR23 signals a debugger
    # trigger. The emulator resumes at the next instruction. Neither a
    # bad successor nor an overlapping block may absorb the freed packet.
    for fault in ("head", "past", "overlap"):
        pool = pair.call("buffer_init", 0x1E2AFD6, POOL, 256, result=True)
        first = pair.call("buffer_alloc", 0x1E2AC18, pool, 32, result=True)
        packet = pair.call("buffer_alloc", 0x1E2AC18, pool, 32, result=True)
        require(first == pool+72 and packet == first+60, "Adjacent pool allocations")
        pair.call("buffer_release", 0x1E2AD56, first)
        block = first - 28
        for cpu in pair.both:
            if fault == "overlap":
                cpu.write(block+8, "I", 64)
            else:
                cpu.write(pool+12, "I", pool if fault == "head" else pool+260)
        before = pair.factory.load(pool, packet-28-pool)
        pair.call("buffer_release", 0x1E2AD56, packet)
        require(pair.factory.load(pool, len(before)) == before, f"Changed free list after {fault}")
        require(pair.factory.read(packet-28, "I") == (0x01234567,), "Released buffer marker")
    return pair.results()


def compare_bulk(elf, app):
    from kernel import SCHEDULER_WINDOWS, seed_scheduler

    pair = KernelPair(elf, app, ((0xA95C, 15360), (0x114C4, 88), (0x18000, 8),
                                  *SCHEDULER_WINDOWS))
    rng = random.Random(0x1E1F90C)
    data = rng.randbytes(15360)
    for machine in pair.both:
        seed_scheduler(machine)
        machine.store(0xA95C, data)
        machine.write(0x18000, "II", 0x18000, 0x18000)
    pair.call("bulk_start", 0x1E1F90C)
    for length in (0, 1, 3, 4, 5, 30, 31, 32, 33, 513, 8192, 12288):
        slots = pair.call("receive_capacity", 0x1E2AE5C, length, result=True)
        stride = (28 + length + 3) & ~3
        require(slots == (12288-44) // stride, "Empty receive pool capacity")
    # A full RX pool rejects a second connection without charging its
    # quota. The last free block includes the packet's own pool header.
    payload = 12288 - 44 - 28 - 32
    packet = pair.call("receive_alloc", 0x1E1DE40, 0, payload, result=True)
    require(packet == POOL + 72, "Maximum receive packet")
    require(pair.call("receive_alloc", 0x1E1DE40, 1, 1, result=True) == 0,
            "Exhausted receive pool")
    require(pair.factory.read(0x114CA, "h") == (0,), "Failed allocation charged to link")
    pair.call("receive_release", 0x1E1DE0A, packet)
    require(pair.call("receive_available", 0x1E1F6D0, 1, payload, result=True) == payload,
            "Receive capacity restored")
    for kind, alloc, release in (("bt", 0x1E1C952, 0x1E1E05C), ("lmp", 0x1E1CD82, 0x1E1CD08)):
        for size in (0, 1, 10, 28, 272, 4096, 16384):
            data = pair.call(kind+"_malloc", alloc, size, result=True, budget=20000)
            pair.call(kind+"_free", release, data)
    # Releasing a queued packet must repair both neighbouring links.
    head = 0x18000
    packets = [pair.call("transmit_alloc", 0x1E1CB4C, 64, result=True) for _ in range(3)]
    for packet in packets:
        pair.call("radio_queue_add", 0x1E0EBDA, packet+12, head)
    first, middle, last = packets
    pair.call("transmit_release", 0x1E1CC3C, middle)
    require(pair.factory.read(first+12, "II") == (last+12, head), "Next TX packet")
    require(pair.factory.read(last+12, "II") == (head, first+12), "Previous TX packet")
    pair.call("transmit_release", 0x1E1CC3C, first)
    pair.call("transmit_release", 0x1E1CC3C, last)
    require(pair.factory.read(head, "II") == (head, head), "Empty TX queue")
    for _ in range(12):
        tx = [pair.call("transmit_alloc", 0x1E1CB4C, length, result=True)
              for length in (0, 17, 33, 200, 380, 1024)]
        pair.call("transmit_shrink", 0x1E1F906, tx[-1], 9)
        rng.shuffle(tx)
        for ptr in tx:
            pair.call("transmit_release", 0x1E1CC3C, ptr)
    for left, right in ((1, 5), (25, 33), (50, 100), (0, 0)):
        pair.call("receive_limit", 0x1E1F346, 0, left)
        pair.call("receive_limit", 0x1E1F346, 1, right)
        packets = []
        for i in range(32):
            size = rng.choice((1, 32, 64, 80, 160, 256, 512, 1024))
            pair.call("receive_capacity", 0x1E2AE5C, size+32, result=True)
            pair.call("receive_available", 0x1E1F6D0, i % 2, size, result=True)
            ptr = pair.call("receive_alloc", 0x1E1DE40, i % 2, size, result=True)
            if ptr:
                packets.append(ptr)
                pair.call("receive_enqueue", 0x1E1DEA6, 0x18000, ptr)
        for machine in pair.both:
            machine.write(0x18000, "II", 0x18000, 0x18000)
        rng.shuffle(packets)
        for ptr in packets:
            pair.call("receive_release", 0x1E1DE0A, ptr)

    # A completed transmission can free the pool just as allocation
    # starts waiting. Capture a real release and replay its RAM effects
    # at entry to the semaphore wait, letting the kernel consume the post.
    pool, ready = 0xA95C, 0x114CC
    pair.call("bulk_start", 0x1E1F90C)
    full = pair.call("transmit_alloc", 0x1E1CB4C, 2976, result=True)
    require(full == pool+72, "Maximum transmit packet")
    pair.call("transmit_release", 0x1E1CC3C, full)
    for cpu in pair.both:
        def complete(address, ticks, *_, m=cpu, released=cpu.load(pool, 3072),
                     sem=cpu.load(ready, 80)):
            m.events.append((address, ticks))
            m.store(pool, released)
            m.store(ready, sem)

        cpu.observe_call(cpu.symbols.get("semaphore_wait", 0x2442), complete)
    pair.call("bulk_start", 0x1E1F90C)
    require(pair.call("transmit_alloc", 0x1E1CB4C, 2976, result=True) == full, "Fill TX pool")
    retry = pair.call("transmit_alloc", 0x1E1CB4C, 17, result=True)
    for cpu in pair.both:
        require(cpu.events == [(ready, 0)], "Wait for the first TX release")
        require(cpu.read(ready+56, "I") == (0,), "Consumed one TX completion")
        require(retry == full and cpu.read(retry+12, "II") == (retry+12, retry+12),
                "Reused the full TX block as an unqueued packet")
    return pair.results()


def compare_packets(elf, app):
    """Compare guards, the queue, free extents and their unused tail bytes."""
    start = 0xE5AC
    pair = KernelPair(elf, app, ((start-16, 2080),))
    rng = random.Random(0x1E0ED9E)
    for size in (96, 128, 256, 512, 1024, 2048):
        for offset in range(4):
            contents = rng.randbytes(2080)
            for machine in pair.both:
                machine.store(start-16, contents)
            pool = pair.call("packet_pool_init", 0x1E0ED9E, start+offset, size, result=True)
            require(pool % 4 == 0, "Packet pool alignment")
            live, pending = [], []
            pair.call("packet_release", 0x1E0E4FE, 0)
            for _ in range(100):
                action = rng.randrange(10)
                if action < 4 or not live:
                    length = rng.choice((0, 1, 2, 3, 9, 16, 24, 36, 68, 127, 256, 512, size))
                    block = pair.call("packet_alloc", 0x1E0E44C, pool, length, result=True)
                    if block:
                        live.append(block)
                        data = rng.randbytes(length)
                        for machine in pair.both:
                            if length:
                                machine.store(block, data)
                elif action < 6:
                    packet = rng.choice(live)
                    pair.call("packet_push", 0x1E0E878, packet)
                    if packet not in pending:
                        pending.append(packet)
                elif action == 6:
                    pair.call("packet_pop", 0x1E0E8DE, pool, result=True)
                elif action < 9:
                    packet = live.pop(rng.randrange(len(live)))
                    pair.call("packet_release", 0x1E0E4FE, packet)
                    if packet in pending:
                        pending.remove(packet)
                else:
                    pair.call("packet_pool_clear", 0x1E0EF0C, pool)
                    live = [p for p in live if p not in pending]
                    pending.clear()
                empty = pair.call("packet_pool_empty", 0x1E0EA96, pool, result=True)
                require(bool(empty) == (not pending), "Controller queue state")
            for packet in live:
                pair.call("packet_release", 0x1E0E4FE, packet)
            capacity = size - (pool - start - offset) - 36
            require(pair.factory.read(pool+28, "H") == (capacity,), "Packet coalescing")

    # A 128-byte pool has 92 bytes after the pool and free block headers.
    # Leaving 20 bytes is insufficient for another packet. Leaving 24
    # bytes permits exactly one more packet with an empty payload.
    for length, split in ((44, True), (45, False), (48, False)):
        pool = pair.call("packet_pool_init", 0x1E0ED9E, start, 128, result=True)
        first = pair.call("packet_alloc", 0x1E0E44C, pool, length, result=True)
        tail = pair.call("packet_alloc", 0x1E0E44C, pool, 0, result=True)
        require(first == start + 40 and bool(tail) == split, "Packet split threshold")
        if split:
            require(tail == first + 68, "Free tail location")
            pair.call("packet_release", 0x1E0E4FE, tail)
        pair.call("packet_release", 0x1E0E4FE, first)
        require(pair.factory.read(pool + 28, "H") == (92,), "Rejoined packet span")
    from kernel import LOCK_DEPTH

    # Simulate an incorrect free extent reaching one word into the
    # next packet. Release must keep the old list and return unlocked.
    pool = pair.call("packet_pool_init", 0x1E0ED9E, start, 256, result=True)
    first = pair.call("packet_alloc", 0x1E0E44C, pool, 16, result=True)
    second = pair.call("packet_alloc", 0x1E0E44C, pool, 16, result=True)
    require(second == first+40, "Adjacent controller packets")
    pair.call("packet_release", 0x1E0E4FE, first)
    for cpu in pair.both:
        cpu.write(first-12, "H", 44)
    before = pair.factory.load(pool, second-24-pool)
    pair.call("packet_release", 0x1E0E4FE, second)
    require(pair.factory.load(pool, len(before)) == before and
            pair.factory.read(second-24, "I") == (0xA5A5A5A5,) and
            pair.factory.read(LOCK_DEPTH, "I") == (0,), "Overlapping free extent")
    counts, coverage = pair.results()

    # Lose one guard word on an otherwise live packet. Release must
    # stop with both the critical section and assertion locks held.
    for guard in (-24, -4):
        pair = KernelPair(elf, app, ((start, 128),))
        pool = pair.call("packet_pool_init", 0x1E0ED9E, start, 128, result=True)
        packet = pair.call("packet_alloc", 0x1E0E44C, pool, 16, result=True)
        for cpu in pair.both:
            def asserting(*_, machine=cpu):
                machine.terminated = True

            cpu.write(packet+guard, "I", 0)
            cpu.cpu.set_reg("icfg", 0x300)
            cpu.observe_call(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), asserting)
        before = pair.factory.load(pool, 128)
        pair.call("packet_release", 0x1E0E4FE, packet)
        for cpu in pair.both:
            require(cpu.terminated and cpu.read(LOCK_DEPTH, "I") == (2,) and
                    cpu.cpu.get_reg("icfg") == 0x100, "Packet release assertion")
            require(cpu.load(pool, 128) == before, "Released a damaged packet")
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)
    return counts, coverage
