"""PI32v2 R3 library calls and mask ROM bindings in both links."""

import struct
import unittest

from machine import ELF, MEMCMP, MEMCPY, MEMSET, STRCMP, STRLEN, Machine

BUFFER = 0x18000


def words(value):
    return struct.unpack("<2I", struct.pack("<d", value))


class RuntimeTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.si = Machine(elf=ELF)

    def test_rom_aliases(self):
        for name, address in (("memcmp", MEMCMP), ("memcpy", MEMCPY), ("memset", MEMSET),
                              ("strcmp", STRCMP), ("strcpy", 0x1127BC), ("strlen", STRLEN)):
            self.assertEqual(self.si.symbols[name], address, name)

    def test_flash_calls(self):
        self.assertEqual(self.si.call("abs", 0xFFFFFFE8), 24)
        self.si.store(BUFFER, b"sys/cfg\0/")
        for key, address in ((ord("/"), BUFFER + 3), (0, BUFFER + 7), (ord("."), 0)):
            self.assertEqual(self.si.call("strchr", BUFFER, key), address)
        data = bytes(range(128))
        for dst, src in ((0, 5), (4, 0), (3, 0), (1, 1)):
            self.si.store(BUFFER, data)
            self.assertEqual(self.si.call("memmove", BUFFER + dst, BUFFER + src, 100), BUFFER + dst)
            self.assertEqual(self.si.load(BUFFER, 128), data[:dst] + data[src:src+100] + data[dst+100:])

    def test_double_abi(self):
        for function, args, expected in (
                ("__floatsidf", (0xFFFFFFE8,), -24),
                ("__floatunsidf", (0xFFFFFFFF,), 4294967295),
                ("__adddf3", words(3.25) + words(-2.5), 0.75),
                ("__subdf3", words(0.5) + words(2.5), -2.0),
                ("__muldf3", words(31) + words(3.2), 31 * 3.2)):
            self.si.call(function, *args)
            self.assertEqual(tuple(self.si.cpu.r[:2]), words(expected), function)
        self.assertEqual(self.si.call("__fixdfsi", *words(-2.75)), 0xFFFFFFFE)
        self.assertEqual(self.si.call("__fixunsdfsi", *words(2147483649.5)), 2147483649)
