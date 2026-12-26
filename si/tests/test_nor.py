"""Check page programming without an image or a physical flash device."""

import unittest

from machine import ELF
from nor import BASE, LIMIT, MAPPED, Nor
from storage import BUFFER


class NorTests(unittest.TestCase):
    def setUp(self):
        self.si = Nor(elf=ELF)

    def test_boundary(self):
        body = bytes(range(256)) + b"abcd"
        self.si.store(BUFFER, body)
        self.assertEqual(self.si.call("flash_write", BUFFER, BASE + 254, len(body)), len(body))
        self.assertEqual(self.si.events, [("program", BASE + 254, body[:2]),
                                          ("program", BASE + 256, body[2:258]),
                                          ("program", BASE + 512, body[258:])])
        self.assertEqual(self.si.load(MAPPED + 254, len(body)), body)
        self.assertEqual(self.si.call("flash_read", BUFFER, BASE + 256, 4), 4)
        self.assertEqual(self.si.load(BUFFER, 4), body[2:6])

    def test_capacity(self):
        self.assertEqual(self.si.call("flash_write_at", BUFFER, 2, LIMIT - 1), 0)
        self.assertEqual(self.si.call("flash_write", BUFFER, LIMIT - 1, 2), 2)
        self.assertEqual(self.si.events, [])

    def test_id_cache(self):
        self.si.call("flash_control", 100, BUFFER)
        self.assertEqual(self.si.events, [("read ID",)])
        self.assertEqual(self.si.read(BUFFER, "I"), (self.si.jedec,))
        self.si.call("flash_control", 100, BUFFER)
        self.assertEqual(self.si.events, [])


class CacheTests(unittest.TestCase):
    def test_inclusive_lines(self):
        from flash_port import ACTIVE, CLOCK, HZ, TAGS, FlashPort
        si = FlashPort(elf=ELF)
        si.seed_cache(MAPPED >> 12)
        si.call("nor_invalidate", BASE + 32, 32, budget=15000)
        for i in range(128):
            tag, other = si.read(TAGS + 16*i, "II")
            self.assertEqual(tag, 0 if i <= 2 else 0xC0000000 | (MAPPED >> 12))
            self.assertEqual(other, 0xC0000000 | (MAPPED >> 12) + 1)
        self.assertEqual(si.read(CLOCK, "I"), (HZ,))
        self.assertEqual(si.read(ACTIVE, "B"), (0,))
        self.assertEqual(si.events, [("suspend",), ("resume",)])
