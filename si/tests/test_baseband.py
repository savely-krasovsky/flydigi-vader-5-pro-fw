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

    def test_link_manager(self):
        connection, descriptor = 0x11394, LINK+1024
        radio = self.radio
        radio.write(connection+116, "I", LINK)
        radio.write(connection+42, "B", 1)
        radio.store(descriptor, b"eEvVMPSDGA11\0")
        radio.call("lmp_request", connection, descriptor, 0, 1, 2, 3, 5, 0x0E, 0x13)
        request = radio.call("transmit_front", CONTROL)
        self.assertEqual(radio.read(request, "8B2H"), (4, 5, 2, 3, 5, 31, 3, 3, 2, 0))
        self.assertEqual(radio.load(request+24, 2), b"\x0f\x13")
        radio.call("transmit_release", request)
        radio.store(descriptor, b"11\0")
        radio.call("lmp_response", connection, descriptor, 6, 7)
        reply = radio.call("transmit_front", CONTROL)
        self.assertEqual(radio.load(reply+24, 2), b"\x06\x07")

    def test_setup_and_detach_sent_once(self):
        connection = 0x11394
        radio = self.radio
        radio.write(connection+116, "I", LINK)
        for reason in (0x13, 0x16):
            radio.call("lmp_setup_complete", connection)
            radio.call("lmp_detach", connection, reason)
        self.assertEqual(radio.read(connection+1, "B"), (0x13,))
        self.assertFalse(radio.call("lmp_detach_idle"))
        for expected in (b"\x62", b"\x0e\x13"):
            packet = radio.call("transmit_front", CONTROL)
            self.assertEqual(radio.load(packet+24, len(expected)), expected)
            radio.call("transmit_release", packet)
        self.assertEqual(radio.call("transmit_front", CONTROL), 0)
