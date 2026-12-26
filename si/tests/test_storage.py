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
