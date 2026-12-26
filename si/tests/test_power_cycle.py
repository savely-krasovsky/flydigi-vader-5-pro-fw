"""Timing and the two distinct sleep callbacks on the board."""

import unittest

from context import JIFFIES, TIMER
from flash import SFC
from kernel import LOCK_DEPTH, TICKS
from machine import ELF
from power_cycle import PowerCycle
from sleep import POWER, USB_IDLE


class CycleTests(unittest.TestCase):
    def test_duration(self):
        # 30 ticks become 9830 cycles at 32768 Hz. The conversion back
        # loses 13 us. An early wake uses the running counter instead.
        for active, duration, ticks in ((0, 299987, 29), (4, 100006, 10)):
            si = PowerCycle(elf=ELF)
            si.prepare_sleep()
            si.p33.regs[0x35] = active
            si.call("power_sleep", budget=50000)
            self.assertEqual(si.read(POWER + 20, "I"), (duration,))
            self.assertEqual(si.read(TICKS, "I"), (ticks,))
            self.assertEqual(si.read(JIFFIES, "I"), (10 + ticks,))
            self.assertEqual(si.read(LOCK_DEPTH, "I"), (0,))
            self.assertEqual(si.regs[TIMER], 65)
            self.assertEqual(si.p33.regs[9], 0xA5)
            self.assertEqual(si.usb[0], 41)
            self.assertEqual(si.regs[0x1E5000] & 64, 64)
            self.assertEqual([v for addr, v in si.writes if addr == SFC], [0, 1])

    def test_veto(self):
        for usb, active, minimum in ((0, 0, 129), (1, 2, 7168), (1, 0, 9831)):
            si = PowerCycle(elf=ELF)
            si.prepare_sleep()
            si.write(USB_IDLE, "I", usb)
            si.write(POWER + 36, "I", minimum)
            si.p33.regs[0x35] = active
            si.call("power_sleep", budget=10000)
            self.assertEqual(si.read(POWER + 20, "I"), (0,))
            self.assertEqual(si.read(LOCK_DEPTH, "I"), (0,))
            self.assertNotIn(SFC, dict(si.writes))

    def test_off(self):
        si = PowerCycle(elf=ELF)
        si.p33.regs.update({addr: 255 for addr in range(0x8099, 0x809E)})
        si.regs[0x1E5050] = 0xFFFF
        si.call("board_power_off")
        self.assertEqual(si.regs[0x1E5050], 4)
        self.assertEqual(si.regs[0x1E5008], 0xFCFF)
        self.assertEqual(si.regs[0x1E500C], 0x300)
        self.assertEqual(si.p33.regs[0x8099], 0xFE)
        self.assertEqual(si.p33.regs[0x809A], 0xFE)
        self.assertEqual(si.p33.regs[0x809B], 0xFD)
        self.assertEqual(si.p33.regs[0x809C], 0xFC)
        self.assertEqual(si.p33.regs[0x809D], 0xFC)

    def test_settings(self):
        si = PowerCycle(elf=ELF)
        si.p33.regs.update({0x94: 7, 0xC0: 58})
        record = bytes([0x55, 7, 8, 224, 0, 198]) + bytes(18)
        si.board_setup(record)
        self.assertEqual(si.read(0x2960, "B"), (8,))
        self.assertEqual(si.read(0x7310 + 27, "B6xB11xB"), (4, 184, 198))
        self.assertEqual(si.read(0x6D90, "I"), (si.symbols["wake_profiles"],))
        self.assertEqual(si.p33.regs[0x94], 3)
