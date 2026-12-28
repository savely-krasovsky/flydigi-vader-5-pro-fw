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
            for size in (0, 5, 6, 32, 65535):
                pair.call("records_read", 0x1E29A7E, key, BUFFER, size, result=True)
                pair.call("records_write", 0x1E29B48, key, BUFFER, size, result=True)
    for address in (bytes(6), b"\0\0\0\0\0\1", b"abcdef", b"\xff"*6):
        for diff in (0, 1, 0x100):
            for machine in pair.both:
                machine.store(ADDRESS, address + (crc_hqx(address, 0) ^ diff).to_bytes(2, "big"))
                machine.store(BUFFER, b"?"*64)
            for size in (5, 6, 7):
                pair.call("records_read", 0x1E29A7E, 102, BUFFER, size, result=True)
    # The read helper validates the chosen store a second time. Writes
    # dispatch immediately after the first return value of one.
    for machine in pair.both:
        machine.script_accept("address", [2, 2, 2])
        machine.script_accept("vm", [1, 0, 1, 0])
        machine.script_accept("config", [1, 1, 1, 1])
    pair.call("records_read", 0x1E29A7E, 121, BUFFER, 32, result=True)
    pair.call("records_write", 0x1E29B48, 121, BUFFER, 32, result=True)
    for machine in pair.both:
        machine.response = -1
    pair.call("records_read", 0x1E29A7E, 121, BUFFER, 32, result=True)

    # No backend accepts the record on the first pass. Reads retry the
    # configuration file once, but writes stop at the end of the registry.
    for machine in pair.both:
        machine.response = 9
        machine.script_accept("address", [0, 0])
        machine.script_accept("vm", [0, 0])
        machine.script_accept("config", [0, 1, 0])
    require(pair.call("records_read", 0x1E29A7E, 121, BUFFER, 32, result=True) == 9,
            "File fallback after an unclaimed read")
    rejected = [(backend, "accept", 121, 0) for backend in ("address", "vm", "config")]
    require(pair.factory.events == rejected + [("config", "accept", 121, 1),
                                                ("config", "read", 121, BUFFER, 32)],
            "Retry only the file backend")
    require(pair.call("records_write", 0x1E29B48, 121, BUFFER, 32, result=True) == 0,
            "No write fallback")
    require(pair.factory.events == rejected, "No record written")
    return pair.results()


def compare_addresses(elf, app):
    from files import BTIF, ERASED, Files, entry

    class AddressFiles(Files):
        def file_open(self, *args):
            # The nested VFS search runs on the caller's task stack.
            self.events.append(("open depth", self.call_stack - self.cpu.get_reg("sp")))
            return super().file_open(*args)

        def file_write(self, handle, data, size, reserved):
            # The eight-byte lookup record precedes the encoded header.
            sp = self.cpu.get_reg("sp")
            require(self.call_stack - sp == 56, "Address writer stack frame")
            require(self.load(sp+8, 4) == self.load(data, 4), "Sealed address header")
            return super().file_write(handle, data, size, reserved)

    pair = StoragePair(elf, app, (*WINDOWS, (0x6D98, 84), (BTIF, 1024),
                                  (0x4FB8, 12), (0x117A8, 8)), AddressFiles)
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

    for key in (0, 102, 103, 110, 65535):
        pair.call("address_accept", 0x1E29D14, key, result=True)
    for data in (valid + entry(110, b"abcde"), valid + valid[:9] + b"x", ERASED[:20]):
        for machine in pair.both:
            machine.store(BTIF, data)
            machine.store(BUFFER, b"abcdefg")
        for key in (102, 110):
            pair.call("address_write", 0x1E29D7C, key, BUFFER, 65535, result=True, budget=50000)
            pair.call("address_read", 0x1E29D2C, key, BUFFER, 6, result=True)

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

    for machine in pair.both:
        machine.store(BTIF, ERASED)
        machine.hook(machine.symbols.get("malloc", 0x1E2E53E),
                     lambda size, *_, m=machine: m.events.append(size) or 0)
    status = pair.call("address_write", 0x1E29D7C, 102, BUFFER, 6, result=True)
    require(status == (-240 & 0xffffffff) and pair.factory.events == [10],
            "Denied address allocation includes the four-byte header")
    require(pair.factory.load(BTIF, len(ERASED)) == ERASED, "Unchanged record on allocation failure")
    return pair.results()


def compare_config(elf, app):
    from files import BTIF, CONFIG, Files, entry

    class MappedFiles(Files):
        def file_close(self, handle, *args):
            self.events.append(("regions at close", self.load(0x6E58, 24)))
            return super().file_close(handle, *args)

    pair = StoragePair(elf, app, (*WINDOWS, (0x6E58, 24), (BUFFER, 1024)), MappedFiles)
    names = b"".join(bytes([i % 3]) + bytes([i + 10])*32 for i in range(20))
    defaults = entry(121, b"abc") + entry(101, names) + entry(700, b"end")
    preferred = entry(121, b"preferred")
    bad = preferred[:-1] + b"!"
    for missing in ({CONFIG}, {BTIF}):
        for machine in pair.both:
            machine.missing = missing
        pair.call("config_start", 0x1E29E6E, result=True)
    for body, overrides, length in ((defaults, preferred, 0), (defaults, preferred, 2049),
                                    (defaults, preferred, len(preferred)),
                                    (defaults, bad, len(bad)), (defaults, preferred, 2048),
                                    (defaults, entry(700, b"test") + bad, len(bad) + 8),
                                    (defaults, entry(121, bytes(800)), 804),
                                    (defaults, entry(121, bytes(801)), 805),
                                    (bad, preferred, 0), (entry(121, bytes(800)), preferred, 0),
                                    (entry(121, bytes(801)), preferred, 0)):
        for machine in pair.both:
            machine.missing = set()
            machine.size[CONFIG] = len(body) + 4
            machine.store(CONFIG + 4, body)
            machine.write(BTIF + 512, "I", length)
            machine.store(BTIF + 516, overrides)
        pair.call("config_start", 0x1E29E6E, result=True, budget=20000)
        if body == defaults and not length:
            for index in (*range(21), 255):
                for size in (31, 32, 33):
                    guard = b"\xa5" * 33
                    for machine in pair.both:
                        machine.store(BUFFER, guard)
                    status = pair.call("config_read_index", 0x1E29FE0, 101, BUFFER,
                                       size, index, result=True, budget=20000)
                    if index >= 20:
                        expected = -250
                    elif size < 32:
                        expected = -254
                    else:
                        expected = 32 if index % 3 else -251
                    require(status == expected & 0xFFFFFFFF, f"Name {index}, capacity {size}")
                    output = bytes([index + 10])*32 + guard[32:] if expected == 32 else guard
                    require(pair.factory.load(BUFFER, 33) == output, f"Name {index} bytes")
        for key in (0, 101, 121, 700):
            for size in (0, 3, 31, 32, 64, 800):
                pair.call("config_read", 0x1E2A066, key, BUFFER, size, result=True, budget=20000)
            for index in (0, 1, 2, 18, 19, 20, 255):
                pair.call("config_read_index", 0x1E29FE0, key, BUFFER, 32, index,
                          result=True, budget=20000)
    return pair.results()
