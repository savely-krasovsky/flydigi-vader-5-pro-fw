"""Read the Switch calibration pages using the host's field widths."""

import unittest

from machine import ELF
from records import FACTORY, USER, Records


def axes(raw):
    word = int.from_bytes(raw, "little")
    return word & 4095, word >> 12


class CalibrationTests(unittest.TestCase):
    def test_defaults(self):
        si = Records(elf=ELF)
        si.records.update({122: bytes(192), 125: bytes(16)})
        si.call("switch_load_calibration")
        for offset in (0x10, 0x1B, 0x26):
            self.assertEqual(si.read(USER + offset, "H"), (0xA1B2,))
        self.assertEqual(si.read(FACTORY + 0x20, "12h"),
                         (0, 0, 0, 16384, 16384, 16384, 0, 0, 0, 15232, 15232, 15232))
        self.assertEqual(si.load(USER + 0x28, 24), si.load(FACTORY + 0x20, 24))
        self.assertEqual(si.load(USER + 0x12, 9), si.load(FACTORY + 0x3D, 9))
        self.assertEqual(si.load(USER + 0x1D, 9), si.load(FACTORY + 0x46, 9))
        for index, value in enumerate((2047, 2048, 2048, 2048, 2048, 2047)):
            self.assertEqual(axes(si.load(FACTORY + 0x3D + 3 * index, 3)), (value, value))
        self.assertEqual(si.read(FACTORY + 0x80, "3h"), (-688, 0, 4038))

    def test_palette(self):
        si = Records(elf=ELF)
        colors = bytes(range(13))
        si.records[125] = b"\x35" + colors + bytes(2)
        for marker in (0x0050, 0xFD00, 0xFD50):
            raw = bytearray(192)
            raw[128:130] = marker.to_bytes(2, "little")
            si.records[122] = raw
            si.call("switch_load_calibration")
            raw[80:93] = colors
            self.assertEqual(si.load(FACTORY, 192), raw)
