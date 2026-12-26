"""Check the flash-off path without a factory binary."""

import unittest

from flash import Flash, PORT_D, ROUTE, SFC
from machine import ELF


class FlashTests(unittest.TestCase):
    def test_flash_pins(self):
        si = Flash(elf=ELF)
        for route in range(4):
            si.regs[ROUTE] = route << 16
            pins = {PORT_D + i * 4: i + 0x30 for i in range(7)}
            si.regs.update(pins)
            si.call("sfc_suspend")
            self.assertEqual(si.regs[SFC] & 1, 0)
            self.assertEqual(si.regs[PORT_D], 0x30 if route else 0x3F)
            si.call("sfc_resume")
            self.assertEqual(si.regs[SFC] & 1, 1)
            self.assertEqual({a: si.regs[a] for a in pins}, pins)

    def test_serial_divider(self):
        si = Flash(elf=ELF)
        si.cache_delay, si.busy_delay = 1, 2
        si.call("sfc_set_rate", 4)
        self.assertEqual(si.regs[SFC + 4], 4)
        self.assertEqual(si.regs[SFC], 1)
        self.assertEqual(si.cache_delay + si.busy_delay, 0)

    def test_standby(self):
        from flash import CLOCK, DIVIDER, Standby
        from sleep import PMU_CONTROL, POWER

        si = Standby(elf=ELF)
        si.regs[DIVIDER] = 0x1312
        si.regs[PMU_CONTROL] = 0x40
        si.write(POWER + 57, "B", 4)
        si.p33.regs[6] = 5
        si.call("regulator_suspend")
        self.assertEqual(si.regs[DIVIDER], 0)
        si.p33.regs[6] = 0xF8
        si.p33.regs[0x35] = 1
        si.pmu_delay = 3
        si.call("standby_enter")
        self.assertEqual(si.p33.regs[6], 0xFD)
        self.assertEqual(si.pmu_delay, 0)
        self.assertEqual(si.read(POWER + 45, "B"), (1,))
        self.assertEqual(si.regs[SFC] & 1, 1)
        si.call("regulator_resume")
        self.assertEqual(si.regs[DIVIDER], 0x1312)
        self.assertTrue(si.regs[CLOCK] & 0x100)
