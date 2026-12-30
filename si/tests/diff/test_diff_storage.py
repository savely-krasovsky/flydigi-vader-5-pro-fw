"""Compare configuration dispatch, bootloader address priority and CRC I/O."""

from binascii import crc_hqx

from addresses import at, field, size
from files import BTIF, CONFIG, ERASED, MAPPING, Files, entry
from kernel import RUNNING, SCHEDULER_WINDOWS
from machine import require
from storage import ADDRESS, BUFFER, CRC_LOCK, Routing
from test_diff_memory import MemoryPair

WINDOWS = ((ADDRESS, size("BootAddress")), (CRC_LOCK, size("Queue")), (BUFFER, 64),
           *SCHEDULER_WINDOWS)


class StoragePair(MemoryPair):
    def check(self, name):
        super().check(name)
        a, b = self.factory.events, self.rebuilt.events
        require(a == b, f"{name}: {a} != {b}")


def test_storage(elf, app):
    pair = StoragePair(elf, app, WINDOWS, Routing)
    for machine in pair.both:
        machine.store(BUFFER, bytes(range(64)))
    for length in range(65):
        pair.call("crc16", BUFFER, length, result=True)
    for status in (-1, 0, 4):
        for machine in pair.both:
            machine.response = status
        pair.call("syscfg_tools_init", result=True)
        for key in (0, 1, 21, 49, 50, 99, 100, 102, 110, 121, 127, 128, 511, 512, 700, 701, 65535):
            for length in (0, 5, 6, 32, 65535):
                pair.call("records_read", key, BUFFER, length, result=True)
                pair.call("records_write", key, BUFFER, length, result=True)
    for address in (bytes(6), b"\0\0\0\0\0\1", b"abcdef", b"\xff"*6):
        for diff in (0, 1, 0x100):
            for machine in pair.both:
                machine.store(ADDRESS, address + (crc_hqx(address, 0) ^ diff).to_bytes(2, "big"))
                machine.store(BUFFER, b"?"*64)
            for length in (5, 6, 7):
                pair.call("records_read", 102, BUFFER, length, result=True)
    # The read helper validates the chosen store a second time. Writes
    # dispatch immediately after the first return value of one.
    for machine in pair.both:
        machine.script_accept("address", [2, 2, 2])
        machine.script_accept("vm", [1, 0, 1, 0])
        machine.script_accept("config", [1, 1, 1, 1])
    pair.call("records_read", 121, BUFFER, 32, result=True)
    pair.call("records_write", 121, BUFFER, 32, result=True)
    for machine in pair.both:
        machine.response = -1
    pair.call("records_read", 121, BUFFER, 32, result=True)

    # No backend accepts the record on the first pass. Reads retry the
    # configuration file once, but writes stop at the end of the registry.
    for machine in pair.both:
        machine.response = 9
        machine.script_accept("address", [0, 0])
        machine.script_accept("vm", [0, 0])
        machine.script_accept("config", [0, 1, 0])
    require(pair.call("records_read", 121, BUFFER, 32, result=True) == 9,
            "File fallback after an unclaimed read")
    rejected = [(backend, "accept", 121, 0) for backend in ("address", "vm", "config")]
    require(pair.factory.events == rejected + [("config", "accept", 121, 1),
                                                ("config", "read", 121, BUFFER, 32)],
            "Retry only the file backend")
    require(pair.call("records_write", 121, BUFFER, 32, result=True) == 0,
            "No write fallback")
    require(pair.factory.events == rejected, "No record written")
    return pair.results()


def test_addresses(elf, app):
    class AddressFiles(Files):
        def fopen(self, *args):
            # The nested VFS search runs on the caller's task stack.
            require(self.call_stack - self.cpu.get_reg("sp") <= 68, "Address reader stack frame")
            return super().fopen(*args)

        def fwrite(self, handle, data, size, reserved):
            # The eight-byte lookup record precedes the encoded header.
            sp = self.cpu.get_reg("sp")
            require(self.call_stack - sp <= 56, "Address writer stack frame")
            require(self.load(sp+8, 4) == self.load(data, 4), "Sealed address header")
            return super().fwrite(handle, data, size, reserved)

    pair = StoragePair(elf, app, (*WINDOWS, (at("btif_cfg"), size("btif_cfg")), (BTIF, 1024),
                                  (at("heap_end"), 12), (at("free_list"), 8)), AddressFiles)
    for machine in pair.both:
        machine.missing.add(BTIF)
    pair.call("syscfg_btif_init", result=True)
    valid = entry(102, b"123456")
    for alignment in (0, 1, 2):
        for data in (ERASED[:20], valid*2, valid + bytes(10), valid[:9] + b"x" + valid):
            for machine in pair.both:
                machine.missing.clear()
                machine.write(at("boot_info"), "B", alignment)
                machine.store(BTIF, data)
            pair.call("syscfg_btif_init", result=True)

    for key in (0, 102, 103, 110, 65535):
        pair.call("btif_eara_check_id", key, result=True)
    for data in (valid + entry(110, b"abcde"), valid + valid[:9] + b"x", ERASED[:20]):
        for machine in pair.both:
            machine.store(BTIF, data)
            machine.store(BUFFER, b"abcdefg")
        for key in (102, 110):
            pair.call("btif_area_write", key, BUFFER, 65535, result=True, budget=50000)
            pair.call("btif_area_read", key, BUFFER, 6, result=True)

    for key in (102, 110, 103):
        for capacity in (0, 1, 5, 6, 7, 16):
            for machine in pair.both:
                machine.store(BTIF, ERASED)
                machine.store(BUFFER, bytes(range(1, 65)))
            pair.call("btif_area_read", key, BUFFER, capacity, result=True)
            for failure in ("missing", "short", "normal", "repeat"):
                for machine in pair.both:
                    machine.missing = {BTIF} if failure == "missing" else set()
                    machine.short = failure == "short"
                pair.call("btif_area_write", key, BUFFER, capacity, result=True, budget=50000)
            for length in (5, 6, 7):
                pair.call("btif_area_read", key, BUFFER, length, result=True)

    for machine in pair.both:
        machine.store(BTIF, ERASED)
        machine.hook("malloc",
                     lambda length, *_, m=machine: m.events.append(length) or 0)
    status = pair.call("btif_area_write", 102, BUFFER, 6, result=True)
    require(status == (-240 & 0xffffffff) and pair.factory.events == [10],
            "Denied address allocation includes the four-byte header")
    require(pair.factory.load(BTIF, len(ERASED)) == ERASED,
                "Unchanged record on allocation failure")
    return pair.results()


def test_btif_failures(elf, app):
    class Interrupted(Files):
        def flash_control(self, command, offset, *_):
            self.events.append(("erase", command, offset))
            return -19 & 0xffffffff

        def fwrite(self, handle, data, length, reserved):
            lock = at("btif_cfg") + 4
            require(self.read(lock + field("Queue.holder"), "I") == self.read(RUNNING, "I"),
                    "Programming without the address mutex")
            require(length == 10, "Program a complete slot")
            return super().fwrite(handle, data, self.partial, reserved)

    pair = StoragePair(elf, app, (*WINDOWS, (at("btif_cfg"), size("btif_cfg")),
                                  (BTIF, len(ERASED))), Interrupted)
    # If the erase fails both slots still need repair. The next check retries
    # the entire sector or both pages, never just the page of the second slot.
    for alignment in (0, 1, 2):
        for machine in pair.both:
            machine.store(BTIF, bytes(20))
            machine.write(at("boot_info"), "B", alignment)
        require(pair.call("syscfg_btif_init", result=True) == 0, "Failed erase at startup")
        erases = [event for event in pair.factory.events if event[0] == "erase"]
        start = BTIF - MAPPING
        once = ([("erase", 204, start), ("erase", 204, start + 256)]
                if alignment == 1 else [("erase", 200, start)])
        require(erases == once * 2, "Address repair retries")

    for key, offset in ((102, 0), (110, 10)):
        for partial in range(11):
            for machine in pair.both:
                machine.store(BTIF, ERASED)
                machine.store(BUFFER, b"abcdef")
                machine.partial = partial
            for retry in (False, True):
                status = pair.call("btif_area_write", key, BUFFER, 6, result=True, budget=50000)
                expected = -247 if retry and partial else (6 if partial == 10 else -242)
                require(status == expected & 0xffffffff, "Interrupted write")
                actual = pair.factory.load(BTIF + offset, 10)
                require(actual == entry(key, b"abcdef")[:partial] + ERASED[:10-partial],
                        "Bytes after an interrupted write")
                if retry and partial:
                    require(not pair.factory.events, "A programmed slot cannot be rewritten")
            pair.call("btif_area_read", key, BUFFER, 6, result=True)
    return pair.results()


def test_config(elf, app):
    class MappedFiles(Files):
        def fclose(self, handle, *args):
            self.events.append(("regions at close",
                            self.load(at("bin_cfg"), size("bin_cfg"))))
            return super().fclose(handle, *args)

    pair = StoragePair(elf, app, (*WINDOWS, (at("bin_cfg"), size("bin_cfg")),
                                  (BUFFER, 1024)), MappedFiles)
    names = b"".join(bytes([i % 3]) + bytes([i + 10])*32 for i in range(20))
    defaults = entry(121, b"abc") + entry(101, names) + entry(700, b"end")
    preferred = entry(121, b"preferred")
    bad = preferred[:-1] + b"!"
    for missing in ({CONFIG}, {BTIF}):
        for machine in pair.both:
            machine.missing = missing
        pair.call("syscfg_file_init", result=True)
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
        pair.call("syscfg_file_init", result=True, budget=20000)
        if body == defaults and not length:
            for index in (*range(21), 255):
                for capacity in (31, 32, 33):
                    guard = b"\xa5" * 33
                    for machine in pair.both:
                        machine.store(BUFFER, guard)
                    status = pair.call("syscfg_bin_group_read", 101, BUFFER,
                                       capacity, index, result=True, budget=20000)
                    if index >= 20:
                        expected = -250
                    elif capacity < 32:
                        expected = -254
                    else:
                        expected = 32 if index % 3 else -251
                    require(status == expected & 0xFFFFFFFF, f"Name {index}, capacity {capacity}")
                    output = bytes([index + 10])*32 + guard[32:] if expected == 32 else guard
                    require(pair.factory.load(BUFFER, 33) == output, f"Name {index} bytes")
        for key in (0, 101, 121, 700):
            for capacity in (0, 3, 31, 32, 64, 800):
                pair.call("syscfg_bin_read", key, BUFFER, capacity, result=True, budget=20000)
            for index in (0, 1, 2, 18, 19, 20, 255):
                pair.call("syscfg_bin_group_read", key, BUFFER, 32, index,
                          result=True, budget=20000)
    return pair.results()
