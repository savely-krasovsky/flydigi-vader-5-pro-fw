"""Exercise the variable-name BR23 clock interface in the component link."""

import unittest

from bus import Bus, CLOCKS
from machine import ELF, STRCMP


class ClockLookupTests(unittest.TestCase):
    def setUp(self):
        self.bus = Bus(elf=ELF)
        self.bus.start()

    def test_clock_names(self):
        bus = self.bus
        bus.write(CLOCKS, "III", 192000000, 64000000, 24000000)
        for rate, names in ((192000000, ("sys",)), (24000000, ("timer", "uart")),
                            (64000000, ("lsb", "spi", "adc", "sd", "plnk", "mcpwm")),
                            (-22 & 0xffffffff, ("UART", "sys1", ""))):
            for name in names:
                bus.store(0x18000, name.encode() + b"\0")
                self.assertEqual(bus.call("clock_rate", 0x18000), rate, name)

    def test_clock_lookup_order(self):
        bus = self.bus
        # A miss walks all nine BR23 names, including UART and PLNK
        # immediately after the short PIN. Each hit ends the walk.
        names = ("sys", "lsb", "uart", "timer", "sd", "spi", "adc", "mcpwm", "plnk")
        offsets = (80, 68, 168, 240, 0, 72, 76, 234, 173)
        base = bus.symbols["literals"]
        reads = []

        def compare(left, right, *_):
            reads.append(right - base)
            return bus.strcmp(left, right)

        bus.hook(STRCMP, compare)
        for count, name in enumerate((*names, "missing"), 1):
            reads.clear()
            bus.store(0x18000, name.encode() + b"\0")
            bus.call("clock_rate", 0x18000)
            self.assertEqual(reads, list(offsets[:count]), name)


if __name__ == "__main__":
    unittest.main()
