"""Device nodes in the source-built SI images."""

import unittest

from charger_start import BOARD_CHARGER, ONLINE, ChargerStart
from machine import ELF, Machine


class DeviceTests(unittest.TestCase):
    def test_registry(self):
        si = ChargerStart(elf=ELF)
        name, ops, config = si.read(si.symbols["devices"], "3I")
        self.assertEqual(si.load(name, 7), b"charge\0")
        self.assertEqual(si.read(ops + 4, "I"), (si.symbols["charger_start"],))
        self.assertEqual(config, BOARD_CHARGER)
        si.prepare([1] * 20, 9)
        si.call("devices_start", budget=30000)
        self.assertEqual(si.read(ONLINE, "BB"), (1, 1))

    def test_comparison(self):
        si = Machine(elf=ELF)
        for pattern, result in ((b"a?c", 0), (b"a*", 3), (b"abc?", 4), (b"abc", 0), (b"ac", 2)):
            si.write(0x1D000, "8s8s", b"abc", pattern)
            self.assertEqual(si.call("device_name_compare", 0x1D000, 0x1D008), result)
