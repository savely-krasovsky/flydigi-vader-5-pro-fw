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
