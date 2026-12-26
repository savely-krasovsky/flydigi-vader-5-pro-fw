"""BR/EDR packet headers and queue ownership."""

import unittest

from baseband import CONTROL, EXCHANGE, FRAME, LINK, Radio, USER
from machine import ELF


class RadioTests(unittest.TestCase):
    def setUp(self):
        self.radio = Radio(elf=ELF)
        self.radio.call("bulk_start")

    def test_descriptor(self):
        radio = self.radio
        radio.write(FRAME+32, "HH", 0x1234, 0xFFFF)
        radio.write(FRAME+90, "BB", 0x17, 0xCF)
        radio.call("radio_tx_prepare", FRAME, 1, EXCHANGE+72, 17, 3, 6)
        self.assertEqual(radio.read(FRAME+24, "2H"), (0, 72))
        self.assertEqual(radio.read(FRAME+32, "4H"), (0x1234, 0xC0B6, 0, 143))
        radio.call("radio_tx_clear", FRAME, 1)
        self.assertEqual(radio.read(FRAME+90, "BB"), (0x17, 0xCE))

    def test_separate_queues(self):
        call = self.radio.call
        packets = []
        for channel in (2, 3, 1):
            packet = call("transmit_alloc", 17)
            self.radio.write(packet+6, "B", channel)
            call("radio_enqueue", LINK, packet)
            packets.append(packet)
        for queue, packet in zip((USER, CONTROL, USER), packets):
            self.assertEqual(call("transmit_front", queue), packet)
            call("transmit_release", packet)
        for queue in (USER, CONTROL):
            self.assertEqual(call("transmit_front", queue), 0)
        self.assertEqual(call("buffer_largest", EXCHANGE), 3000)
