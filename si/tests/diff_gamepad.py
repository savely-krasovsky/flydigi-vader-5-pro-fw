"""Check report formats and the application service that drives them."""

from itertools import product
from random import Random

from board import CONTROLLER
from diff_kernel import KernelPair
from machine import MEMCPY, RETURN


def compare_reports(elf, app):
    rng = Random(0x1E0890A)
    pair = KernelPair(elf, app, ((CONTROLLER, 6712),))
    def publish(*args):
        # The Xbox branch ends with a mask ROM copy into the send buffer.
        pair.factory.cpu.set_reg("rets", RETURN)
        return pair.factory.copy(*args)

    pair.factory.hook(MEMCPY, publish)
    for name, start, end in (("xbox_update", 0x1E0890A, 0x1E08D5C),
                             ("switch_update", 0x1E08976, 0x1E08A58)):
        pair.factory.hook(end, lambda *_: pair.factory.cpu.set_reg("rets", RETURN))
        for mask, hat, y in product((0, *(1 << i for i in range(18)), 0xffffffff),
                                    (*range(8), 15), (0, 0x7fff, 0x8000, 0xffff)):
            initial = rng.randbytes(6712)
            lt, rt = rng.randrange(256), rng.randrange(256)
            for cpu in pair.both:
                cpu.store(CONTROLLER, initial)
                cpu.write(CONTROLLER+11, "BBB", hat, lt, rt)
                cpu.write(CONTROLLER+288, "I", mask)
                cpu.write(CONTROLLER+652, "H", y)
                cpu.write(CONTROLLER+656, "H", y ^ 0xffff)
            # Loop state immediately after translating the directional pad.
            pair.factory.cpu.set_reg(9, CONTROLLER)
            pair.factory.cpu.set_reg(10, 0x1E14570)
            pair.factory.call(start, mask, hat, lt, rt)
            pair.rebuilt.call(name)
            pair.check(name)
    return pair.results()
