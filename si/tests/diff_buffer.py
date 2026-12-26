"""Compare all bytes in a controller pool, including old free-list links."""

import random

from diff_kernel import KernelPair
from machine import require

POOL = 0xB55C


def compare(elf, app):
    pair = KernelPair(elf, app, ((POOL - 4, 4112),))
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
    return pair.results()
