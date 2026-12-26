"""Independent expectations for endpoint selection and power restoration."""

import unittest

from machine import ELF
from usb import CONTROL, DEVICE, INDEX, IO, WORK, Usb


class UsbTests(unittest.TestCase):
    def test_access(self):
        si = Usb(elf=ELF)
        si.usb[(2, 20)] = 0x57
        si.usb[(2, 21)] = 0x13
        self.assertEqual(si.call("usb_rx_status", 2), 0x1357)
        si.call("usb_stall")
        self.assertEqual(si.usb[INDEX], 0)
        self.assertEqual(si.usb[(0, 17)], 0x60)
        si.regs[CONTROL] = 1
        self.assertEqual(si.call("usb_rx_status", 2), 0)
        self.assertEqual(si.usb[INDEX], 0)

    def test_endpoint_interrupt_masks(self):
        si = Usb(elf=ELF)
        for direction, reg in (("tx", 7), ("rx", 9)):
            si.usb[reg], si.usb[reg + 1] = 3, 0xA0
            si.call("usb_enable_" + direction, 8)
            self.assertEqual((si.usb[reg], si.usb[reg + 1]), (3, 0xA1))
            si.call("usb_disable_" + direction, 1)
            self.assertEqual((si.usb[reg], si.usb[reg + 1]), (1, 0xA1))
            si.call("usb_disable_" + direction, -1)
            self.assertEqual((si.usb[reg], si.usb[reg + 1]), (0, 0))

    def test_reply_length(self):
        si = Usb(elf=ELF)
        si.write(DEVICE + 4, "I", WORK)
        si.store(WORK + 128, b"reply")
        for requested, count, short in ((0, 0, 0), (3, 3, 0), (5, 5, 0), (9, 5, 1), (65537, 1, 0)):
            si.store(WORK, b"......")
            self.assertEqual(si.call("usb_stage", DEVICE, requested, WORK + 128, 5), WORK)
            self.assertEqual(si.read(DEVICE + 2, "HII"), (count, WORK, WORK))
            self.assertEqual(si.read(DEVICE + 21, "B"), (short,))
            self.assertEqual(si.load(WORK, 6), b"reply"[:count].ljust(6, b"."))

    def test_power(self):
        si = Usb(elf=ELF)
        si.write(DEVICE, "B", 57)
        si.call("usb_bus_reset", DEVICE)
        self.assertEqual(si.read(DEVICE + 20, "B"), (2,))
        # Disable EP1..EP4 in order without interrupting the control endpoint.
        writes = [value for reg, _, write, value in si.io if write and reg == CONTROL]
        self.assertEqual(writes, [0x100005, 0x300005, 0x700005, 0xF00005])
        self.assertEqual(si.regs[CONTROL], 0xF00005)
        self.assertEqual(si.usb[0], 0)
        si.call("usb_suspend")
        self.assertEqual(si.regs[IO], 0x944)
        self.assertFalse(si.regs[CONTROL] & 1)
        si.call("usb_resume")
        self.assertEqual(si.regs[IO], 0x44)
        self.assertTrue(si.regs[CONTROL] & 1)
        self.assertEqual(si.usb[0], 57)
        self.assertEqual(si.read(DEVICE + 20, "B"), (3,))
