"""Decode the actual Main sample, then follow the axes into Switch reports."""

import struct
import unittest
from collections import deque

from board import CONTROLLER, INPUT, Board, packet
from machine import ELF


def negate(value):
    return -value if value != -32768 else value


class InputTests(unittest.TestCase):
    def setUp(self):
        self.si = Board(elf=ELF)

    def test_full_range(self):
        for value in range(256):
            self.si.transfer(packet(0x24, bytes([value]) * 24))
            for name in ("lx", "rx"):
                self.assertEqual(self.si.call("sample_" + name), value * 257)
            for name in ("ly", "ry"):
                self.assertEqual(self.si.call("sample_" + name), 65535 - value * 257)
            for name in ("lt", "rt"):
                self.assertEqual(self.si.call("sample_" + name), value)
            self.assertEqual(self.si.call("sample_battery"), value & 15)

    def test_axis_history(self):
        si = self.si
        history = deque([(0,) * 6] * 3, maxlen=3)
        for y in (-32768, 0, 32767, -1, 1, 326, -458):
            sample = bytes(10) + struct.pack("<6h", y, y, 57, -2, negate(y), -3) + bytes(2)
            si.transfer(packet(0x24, sample))
            history.append((-2, y, -3, y, negate(y), 57))
            self.assertEqual(si.call("motion_push"), 57)
            self.assertEqual(si.read(CONTROLLER + 140, "5h"), (-2, -3, y, y, negate(y)))
            si.cpu.poke(INPUT, b"?" * 64)
            si.call("motion_pack", INPUT)
            packed = b"".join(struct.pack("<6h", *sample) for sample in history)
            self.assertEqual(si.cpu.peek(INPUT, 64), b"?" * 23 + packed + b"?" * 5)


if __name__ == "__main__":
    unittest.main()
