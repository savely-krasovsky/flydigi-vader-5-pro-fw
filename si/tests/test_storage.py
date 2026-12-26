"""Check storage priorities independently of the reference image."""

import unittest
from binascii import crc_hqx

from machine import ELF
from storage import ADDRESS, BUFFER, Routing


class StorageTests(unittest.TestCase):
    def setUp(self):
        self.si = Routing(elf=ELF)

    def test_port(self):
        self.si.store(BUFFER, b"123456789")
        self.assertEqual(self.si.call("crc16", BUFFER, 9), 0x31C3)
        self.assertEqual(self.si.call("crc16", BUFFER, 0), 0)

    def test_address(self):
        address = b"abcdef"
        self.si.store(ADDRESS, address + crc_hqx(address, 0).to_bytes(2, "big"))
        self.assertEqual(self.si.call("records_read", 102, BUFFER, 5), 0)
        self.assertEqual(self.si.events, [])
        self.assertEqual(self.si.call("records_read", 102, BUFFER, 8), 6)
        self.assertEqual(self.si.events, [])
        self.assertEqual(self.si.load(BUFFER, 6), address)

    def test_backend_registry(self):
        symbols = self.si.symbols
        stores = (
            ("address_store", "address_start", "address_accept", "address_read",
             "address_write", None, None),
            ("vm_store", "vm_start", "vm_accept", "vm_read", "vm_write", "vm_write_dma", None),
            ("file_store", "config_start", "config_accept", "config_read", None, None,
             "config_read_index"),
        )
        cursor = symbols["stores"]
        for name, *callbacks in stores:
            self.assertEqual(symbols[name], cursor)
            self.assertEqual(self.si.read(cursor, "6I"),
                             tuple(symbols[c] if c else 0 for c in callbacks))
            cursor += 24
        self.assertEqual(cursor, symbols["stores_end"])

    def test_file_system_registry(self):
        symbols = self.si.symbols
        operations = (
            "sdfile_name", "sd_mount", None, None, None, None,
            "sd_open", "sd_read", "sd_write", "sd_seek", "sd_length", "sd_tell",
            None, "sd_get_name", None, "sd_close", None, None, None, None,
            None, None, "sd_attributes", None, None,
        )
        start = symbols["file_systems"]
        self.assertEqual(start, symbols["sdfile_ops"])
        self.assertEqual(symbols["file_systems_end"] - start, 4 * len(operations))
        self.assertEqual(self.si.read(start, "25I"),
                         tuple(symbols[name] if name else 0 for name in operations))

    def test_component_clips_name_and_advances_past_full_path_segment(self):
        self.si.store(BUFFER, b"/aBcdefghijklmnopqr/next\0")
        self.si.store(BUFFER+32, b"?"*17)
        cursor = self.si.call("sd_path_component", BUFFER, BUFFER+32)
        self.assertEqual(self.si.load(BUFFER+32, 17), b"ABCDEFGHIJKLMNO\0?")
        self.assertEqual(self.si.load(cursor, 5), b"next\0")

    def test_wildcard_consumes_pattern_positions_through_dot(self):
        for pattern, status in ((b"t?sT.AbC", 0), (b"*----abc", 0), (b"*.abc", -1)):
            self.si.write(BUFFER, "16s16s", b"test.abc", pattern)
            actual = self.si.call("sd_name_compare", BUFFER, BUFFER+16)
            self.assertEqual(actual, status & 0xFFFFFFFF)

    def test_acceptance_recheck(self):
        self.si.response = 4
        self.si.script_accept("address", [2, 2])
        self.si.script_accept("vm", [1, 0, 1])
        self.si.script_accept("config", [1])
        self.assertEqual(self.si.call("records_read", 121, BUFFER, 32), 4)
        self.assertEqual(self.si.events, [
            ("address", "accept", 121, 2),
            ("vm", "accept", 121, 1),
            ("vm", "accept", 121, 0),
            ("config", "accept", 121, 1),
            ("config", "read", 121, BUFFER, 32),
        ])
        self.assertEqual(self.si.call("records_write", 121, BUFFER, 32), 4)
        self.assertEqual(self.si.events, [
            ("address", "accept", 121, 2),
            ("vm", "accept", 121, 1),
            ("vm", "write", 121, BUFFER, 32),
        ])

    def test_precedence(self):
        self.si.response = -1
        self.si.call("records_start")
        self.assertEqual(self.si.events, [(s, "start") for s in ("address", "vm", "config")])
        for key, sources in ((21, ["vm"]), (121, ["vm", "config"]), (128, ["config", "config"]),
                             (512, ["config"]), (102, ["address", "config"])):
            self.si.call("records_read", key, BUFFER, 6)
            self.assertEqual([e[0] for e in self.si.events], sources)
        self.assertEqual(self.si.call("records_write", 512, BUFFER, 6), 0)
        self.assertEqual(self.si.events, [])


class AddressTests(unittest.TestCase):
    def setUp(self):
        from files import Files
        self.si = Files(elf=ELF)
        self.si.call("address_start")

    def test_write_once(self):
        from files import BTIF, entry
        self.si.store(BUFFER, b"abcdef")
        self.assertEqual(self.si.call("address_write", 110, BUFFER, 3, budget=50000), 3)
        self.assertEqual(self.si.load(BTIF, 20), b"\xff"*10 + entry(110, b"abc\0\0\0"))
        self.assertEqual(self.si.call("address_write", 110, BUFFER, 6), (-247) & 0xFFFFFFFF)
        self.assertEqual(self.si.call("address_read", 110, BUFFER, 6), 6)
        self.assertEqual(self.si.load(BUFFER, 6), b"abc\0\0\0")

    def test_slots_are_independently_bounded(self):
        from files import BTIF, entry
        self.si.store(BUFFER, b"abcdefg")
        self.assertEqual(self.si.call("address_write", 102, BUFFER, 65535, budget=50000), 6)
        self.assertEqual(self.si.call("address_write", 110, BUFFER + 1, 6, budget=50000), 6)
        self.assertEqual(self.si.load(BTIF, 20), entry(102, b"abcdef") + entry(110, b"bcdefg"))
        self.assertIsNone(self.si.opened)

    def test_damaged_slot_stays_occupied_until_startup(self):
        from files import BTIF, entry
        damaged = entry(102, b"abcdef")[:-1] + b"x"
        self.si.store(BTIF, damaged)
        self.assertEqual(self.si.call("address_read", 102, BUFFER, 6), (-243) & 0xFFFFFFFF)
        self.assertEqual(self.si.call("address_write", 102, BUFFER, 6), (-247) & 0xFFFFFFFF)
        self.assertEqual(self.si.load(BTIF, 10), damaged)

    def test_slot_identifies_key(self):
        from files import BTIF, entry
        self.si.store(BTIF, entry(110, b"abcdef"))
        self.assertEqual(self.si.call("records_read", 102, BUFFER, 6), 6)
        self.assertEqual(self.si.load(BUFFER, 6), b"abcdef")

    def test_shared_erase(self):
        from files import BTIF, ERASED, entry
        self.si.store(BTIF, entry(102, b"abcdef") + bytes(10) + bytes(600))
        self.si.write(0x69C0, "B", 1)
        self.si.call("address_start")
        self.assertEqual(self.si.events[-2:], [("erase", 204, 0x1C0000), ("erase", 204, 0x1C0100)])
        self.assertEqual(self.si.load(BTIF, 513), ERASED[:512] + b"\0")


class ConfigTests(unittest.TestCase):
    def test_override_and_fallback(self):
        from files import Files, CONFIG, BTIF, entry
        si = Files(elf=ELF)
        defaults = entry(121, b"base") + entry(122, b"calibration")
        si.size[CONFIG] = 4 + len(defaults)
        si.store(CONFIG + 4, defaults)
        override = entry(121, b"local")
        si.write(BTIF + 512, "I", len(override))
        si.store(BTIF + 516, override)
        self.assertEqual(si.call("config_start"), 0)
        self.assertEqual(si.call("config_read", 121, BUFFER, 32), 5)
        self.assertEqual(si.load(BUFFER, 5), b"local")
        self.assertEqual(si.call("config_read", 122, BUFFER, 32), 11)
        self.assertEqual(si.load(BUFFER, 11), b"calibration")
        si.store(BTIF + 520, b"!")
        self.assertEqual(si.call("config_read", 121, BUFFER, 32), 4)
        self.assertEqual(si.load(BUFFER, 4), b"base")

    def test_override_length_limit(self):
        from files import Files, CONFIG, BTIF, entry

        for length in (800, 801):
            si = Files(elf=ELF)
            defaults = entry(121, b"base")
            si.size[CONFIG] = 4 + len(defaults)
            si.store(CONFIG + 4, defaults)
            override = entry(121, bytes(length))
            si.write(BTIF + 512, "I", len(override))
            si.store(BTIF + 516, override)
            self.assertEqual(si.call("config_start", budget=50000), 0)
            actual = si.call("config_read", 121, BUFFER, 800, budget=50000)
            self.assertEqual(actual, 800 if length == 800 else 4)
            self.assertEqual(si.load(BUFFER, actual), bytes(800) if length == 800 else b"base")

    def test_indexed_names(self):
        from files import Files, CONFIG, entry
        si = Files(elf=ELF)
        names = bytes(33*19) + b"\1" + b"controller".ljust(32, b"\0")
        si.store(CONFIG + 4, entry(101, names))
        si.call("config_start")
        self.assertEqual(si.call("config_read", 101, BUFFER, 32, budget=20000), (-251) & 0xFFFFFFFF)
        self.assertEqual(si.call("config_read_index", 101, BUFFER, 32, 19, budget=20000), 32)
        self.assertEqual(si.load(BUFFER, 10), b"controller")
        self.assertEqual(si.call("config_read_index", 101, BUFFER, 32, 20), (-250) & 0xFFFFFFFF)
