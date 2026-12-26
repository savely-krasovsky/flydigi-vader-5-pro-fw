"""Power-on banks and the profile upload path from Main."""

import unittest

from board import BOARD, BUFFER, CONTROLLER, Board, packet
from bus import ENABLE_IRQ, LED_SPI
from led import Lights
from machine import ELF


class LightingTests(unittest.TestCase):
    def setUp(self):
        self.si = Board(elf=ELF)
        self.patterns = self.si.symbols["patterns"]

    def test_pattern_headers(self):
        si = self.si
        for bank in range(22):
            pattern = self.patterns + 320 * bank
            fmt, flags, first, last, interval, brightness, leds = si.read(pattern + 1, "7B")
            self.assertEqual((fmt, first, leds), (3, 0, 10))
            self.assertLess(last, 10)
            si.call("animation_loop", bank)
            self.assertEqual(si.read(CONTROLLER + 1892, "BBHBB"),
                             (first, last, interval * 10, brightness, flags))
            self.assertEqual(si.cpu.peek(CONTROLLER + 4677, 320), si.cpu.peek(pattern, 320))

    def test_successor(self):
        si = self.si
        si.call("animation_select", 1, 1)
        si.call("animation_loop", 4)
        si.call("animation_loop", 7)
        self.assertEqual(si.read(CONTROLLER + 9, "2B"), (1, 7))
        self.assertEqual(si.read(CONTROLLER + 280, "B"), (1,))
        self.assertEqual(si.read(CONTROLLER + 1964, "I"), (1,))

    def test_replace_profile(self):
        si = self.si
        data = si.cpu.peek(self.patterns + 320 * 4, 320)
        si.write(BOARD + 60, "IHBBHHI", BUFFER, 400, 0, 0, 0, 0, si.symbols["animation_upload"])
        for index, start in enumerate(range(0, 320, 24)):
            part = data[start:start + 24]
            chunk = bytes([index, 14, len(part)]) + part
            self.assertEqual(si.transfer(packet(0x31, chunk)), packet(0x31, bytes([index])))
        self.assertEqual(si.cpu.peek(self.patterns, 320), data)
        self.assertEqual(si.cpu.peek(CONTROLLER + 4677, 320), data)
        self.assertEqual(si.read(CONTROLLER + 1892, "BBHBB"), (0, 1, 30, 20, 0))


class OutputTests(unittest.TestCase):
    def setUp(self):
        self.si = Lights(elf=ELF)
        self.si.start_leds()

    def test_strip_order(self):
        si = self.si
        si.write(CONTROLLER + 1892, "BBHB", 0, 9, 10, 100)
        si.write(CONTROLLER + 134, "H", 3)
        si.cpu.poke(CONTROLLER + 1026, bytes([0, 255, 7]) * 10)
        si.cpu.poke(CONTROLLER + 996, bytes([255, 0, 7]) * 10)
        si.call("render_tick")
        self.assertEqual(si.cpu.peek(CONTROLLER + 1898, 30), bytes([76, 179, 7]) * 10)
        self.assertEqual(si.cpu.peek(CONTROLLER + 1928, 30), bytes([179, 76, 7]) * 10)
        self.assertTrue(si.regs[LED_SPI] & ENABLE_IRQ)
        si.finish_leds()
        self.assertFalse(si.regs[LED_SPI] & ENABLE_IRQ)
        self.assertEqual(si.events[-1][0], "ready")

    def test_direct_color_bits(self):
        si = self.si
        for channel in range(256):
            colors = bytes((channel + i) & 255 for i in range(30))
            si.cpu.poke(BUFFER, colors)
            si.call("led_upload", BUFFER, 30)
            expected = bytes(0xFC if b == "1" else 0xC0 for x in colors for b in f"{x:08b}")
            self.assertEqual(si.waveform, expected + b"\0")
            si.finish_leds()

    def test_dock_takes_over(self):
        si = self.si
        si.write(BOARD + 104, "B", 4)
        si.call("render_tick")
        self.assertIsNone(si.waveform)
        self.assertEqual(si.read(CONTROLLER + 134, "H"), (0,))

    def test_rollover(self):
        si = self.si
        si.call("animation_select", 1, 1)
        si.call("animation_loop", 4)
        si.write(CONTROLLER + 1892, "BBH", 7, 7, 1)
        si.call("render_tick")
        self.assertEqual(si.read(CONTROLLER + 1964, "I"), (2,))
        si.finish_leds()
        si.call("render_tick")
        self.assertEqual(si.read(CONTROLLER + 9, "B"), (4,))
        self.assertEqual(si.read(CONTROLLER + 1960, "II"), (0, 0))
        self.assertEqual(si.read(CONTROLLER + 280, "B"), (0,))


if __name__ == "__main__":
    unittest.main()
