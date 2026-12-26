"""Execute the two kernels independently. Check the same RAM after each call."""

import itertools
import random
from collections import Counter

from kernel import ITEMS, LIST, LOCK_DEPTH, QUEUE, STORAGE, members
from machine import Machine, require


class KernelPair:
    def __init__(self, elf, app, windows):
        self.factory = Machine(app=app)
        self.rebuilt = Machine(elf=elf)
        self.both = self.factory, self.rebuilt
        self.counts = Counter()
        self.windows = (*windows, (LOCK_DEPTH, 4))

    def call(self, name, address, *args, result=False):
        left = self.factory.call(address, *args)
        right = self.rebuilt.call(name, *args)
        if result:
            require(left == right, f"{name}{args}: {left} != {right}")
        self.check(name)
        return left

    def check(self, name):
        a = self.factory.cpu
        b = self.rebuilt.cpu
        require(a.get_reg("icfg") == b.get_reg("icfg"), f"{name}: interrupt mask")
        for start, size in self.windows:
            before, after = a.peek(start, size), b.peek(start, size)
            if before != after:
                offset = next(i for i in range(size) if before[i] != after[i])
                raise AssertionError(f"{name} RAM at {start+offset:#x}: "
                                     f"{before[offset]} != {after[offset]}")
        self.counts[name] += 1

    def results(self):
        return self.counts, self.factory.coverage()


def compare(elf, app):
    pair = KernelPair(elf, app, ((LIST - 16, 1024),))
    rng = random.Random(0x2152)
    for n in range(1, 17):
        # Reuse the records with nonzero padding and stale list pointers.
        initial = rng.randbytes(1024)
        for machine in pair.both:
            machine.cpu.poke(LIST - 16, initial)
        pair.call("list_init", 0x2152, LIST)
        keys = [rng.choice((0, 1, 2, 3, 0x80000000, 0xFFFFFFFF)) for _ in range(n)]
        for i, key in enumerate(keys):
            node = ITEMS + 20 * i
            for machine in pair.both:
                machine.write(node, "I", key)
                machine.write(node + 12, "I", i)
            pair.call("list_insert", 0x1804, LIST, node)
        expected = sorted(range(n), key=keys.__getitem__)
        require(list(members(pair.factory, LIST)) == expected, "Delay list ordering")
        # Append and remove at and around the round-robin cursor.
        for machine in pair.both:
            machine.write(LIST + 4, "I", ITEMS + 20 * (n // 2))
        for i in range(n, n + 3):
            pair.call("list_append", 0x1282, LIST, ITEMS + 20 * i)
        nodes = list(range(n + 3))
        rng.shuffle(nodes)
        while nodes:
            pair.call("list_remove", 0x1254, ITEMS + 20 * nodes.pop(), result=True)
            list(members(pair.factory, LIST))

    for count, width in itertools.product((1, 2, 8, 255), (0, 1, 4, 23)):
        data = rng.randbytes(96)
        for machine in pair.both:
            machine.cpu.poke(QUEUE - 8, data)
        kind = 2 if not width else 0
        pair.call("queue_init", 0x2164, count, width, STORAGE, QUEUE, kind, result=True)
    for count in (0, 1, 2, 254, 255, 256, 0xFFFFFFFF):
        pair.call("semaphore_create", 0x2424, QUEUE, count)
    return pair.results()
