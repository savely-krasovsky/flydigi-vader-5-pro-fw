"""Exercise the SI dual-image storage path using synthetic NOR data."""

from binascii import crc_hqx
from itertools import product
from random import Random

from board import CONTROLLER
from diff_kernel import KernelPair
from machine import require
from nor import BASE, Nor
from storage import BUFFER


class UpdatePort(Nor):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.hook(self.symbols.get("task_delay", 0x1908),
                  lambda ticks, *_: self.events.append(("delay", ticks)))
        self.hook(self.symbols.get("watchdog_feed", 0x1E00FA4),
                  lambda *_: self.events.append(("feed",)))


def compare(elf, app):
    pair = KernelPair(elf, app, ((BUFFER, 1024), (CONTROLLER, 6712)), UpdatePort)
    rng = Random(0x1E0F192)
    body = rng.randbytes(1024)
    for cpu in pair.both:
        cpu.store(BUFFER, body)
        cpu.write(0x69C0+16, "I", BASE)
    require(pair.call("update_base", 0x1E2C7AE, result=True) == BASE, "Running image base")
    for seed, length in product((0, 0x1234, 0xffff), (0, 1, 17, 32, 255, 512, 1024)):
        result = pair.call("update_crc", 0x1E0F160, seed, BUFFER, length, result=True, budget=20000)
        require(result == crc_hqx(body[:length], seed), "Continued image CRC")
    for call, address in (("update_header_crc", 0x1E0F18C), ("update_entry_crc", 0x1E0F2EE)):
        require(pair.call(call, address, BUFFER+2, result=True) == crc_hqx(body[2:32], 0),
                "Directory entry check")
    for arg, result in ((0, -2), (BUFFER, -1), (BUFFER, 0)):
        if not result:
            for cpu in pair.both:
                cpu.write(arg, "H", crc_hqx(body[2:32], 0))
        require(pair.call("update_validate", 0x1E0F2F4, arg, result=True) == result & 0xffffffff,
                "Entry validation")
    for offset in range(0, 512, 32):
        pair.call("update_transform", 0x1E29844, rng.randrange(65536), BUFFER+offset, offset)
    pair.call("update_read", 0x1E0F2B4, BUFFER, 0x10000, 32, result=True)
    for align, length in product((1, 2, 4, 8, 16, 255), (0, 1, 255, 256, 257, 4095, 4096, 65535)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+85, "B", align)
        size = pair.call("update_round", 0x1E0F2B8, length, result=True)
        unit = {1: 256, 16: 4096}.get(align, 1)
        require(size == (length+unit-1) & -unit, "Partition alignment")

    for start, size in product((0, 0x100, 0xf00, 0x1000, 0x6100, 0xf000, 0xff00),
                               (0, 1, 255, 256, 257, 4095, 4096, 0x3001, 65535, 65536, 0x23401)):
        pair.call("update_erase", 0x1E0F192, BASE+start, size, budget=200000)
        events = pair.factory.events
        require(events == pair.rebuilt.events, f"NOR erase {start:#x} + {size:#x}")
        address = BASE + start
        for index, (kind, *args) in enumerate(events):
            if kind == "erase":
                require(events[index-1] == ("feed",) and args[1] == address, "Contiguous erasure")
                address += {204: 256, 200: 4096, 201: 65536}[args[0]]
        require(address == BASE+start+((size+255) & -256), "Full page count")
    return pair.results()
