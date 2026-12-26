"""Compare configuration dispatch, bootloader address priority and CRC I/O."""

from binascii import crc_hqx

from diff_memory import MemoryPair
from kernel import SCHEDULER_WINDOWS
from machine import require
from storage import ADDRESS, BUFFER, CRC_LOCK, Routing

WINDOWS = ((ADDRESS, 8), (CRC_LOCK, 80), (BUFFER, 64), *SCHEDULER_WINDOWS)


class StoragePair(MemoryPair):
    def check(self, name):
        super().check(name)
        a, b = self.factory.events, self.rebuilt.events
        require(a == b, f"{name}: {a} != {b}")


def compare(elf, app):
    pair = StoragePair(elf, app, WINDOWS, Routing)
    for machine in pair.both:
        machine.store(BUFFER, bytes(range(64)))
    for size in range(65):
        pair.call("crc16", 0x1E026C4, BUFFER, size, result=True)
    for status in (-1, 0, 4):
        for machine in pair.both:
            machine.response = status
        pair.call("records_start", 0x1E29BB0, result=True)
        for key in (0, 1, 21, 49, 50, 99, 100, 102, 110, 121, 127, 128, 511, 512, 700, 701, 65535):
            for size in (0, 5, 6, 32):
                pair.call("records_read", 0x1E29A7E, key, BUFFER, size, result=True)
                pair.call("records_write", 0x1E29B48, key, BUFFER, size, result=True)
    for address in (bytes(6), b"\0\0\0\0\0\1", b"abcdef", b"\xff"*6):
        for diff in (0, 1, 0x100):
            for machine in pair.both:
                machine.store(ADDRESS, address + (crc_hqx(address, 0) ^ diff).to_bytes(2, "big"))
                machine.store(BUFFER, b"?"*64)
            for size in (5, 6, 7):
                pair.call("records_read", 0x1E29A7E, 102, BUFFER, size, result=True)
    return pair.results()


def compare_addresses(elf, app):
    from files import BTIF, ERASED, Files, entry
    pair = StoragePair(elf, app, (*WINDOWS, (0x6D98, 84), (BTIF, 1024),
                                  (0x4FB8, 12), (0x117A8, 8)), Files)
    for machine in pair.both:
        machine.missing.add(BTIF)
    pair.call("address_start", 0x1E29C86, result=True)
    valid = entry(102, b"123456")
    for alignment in (0, 1, 2):
        for data in (ERASED[:20], valid*2, valid + bytes(10), valid[:9] + b"x" + valid):
            for machine in pair.both:
                machine.missing.clear()
                machine.write(0x69C0, "B", alignment)
                machine.store(BTIF, data)
            pair.call("address_start", 0x1E29C86, result=True)

    for key in (102, 110, 103):
        for size in (0, 1, 5, 6, 7, 16):
            for machine in pair.both:
                machine.store(BTIF, ERASED)
                machine.store(BUFFER, bytes(range(1, 65)))
            pair.call("address_read", 0x1E29D2C, key, BUFFER, size, result=True)
            for failure in ("missing", "short", "normal", "repeat"):
                for machine in pair.both:
                    machine.missing = {BTIF} if failure == "missing" else set()
                    machine.short = failure == "short"
                pair.call("address_write", 0x1E29D7C, key, BUFFER, size, result=True, budget=50000)
            for length in (5, 6, 7):
                pair.call("address_read", 0x1E29D2C, key, BUFFER, length, result=True)
    return pair.results()
