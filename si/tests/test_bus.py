"""Drive the actual port and SPI interrupt vectors without a factory image."""

import unittest

from board import CONTROLLER, RX, TX, packet
from bus import (ADDRESS, CLOCKS, COUNT, LED_SPI, DIRECTION, DMA_IRQ, EDGE, ENABLE_IRQ, MUX, PHASE, PORT_IRQ,
                 RECEIVE, SPI, WAKE, Bus)
from machine import ELF, IRQ_CONTROL, STRCMP, VECTORS


class BusTests(unittest.TestCase):
    def setUp(self):
        self.bus = Bus(elf=ELF)
        self.bus.start()

    def test_start(self):
        bus = self.bus
        self.assertEqual(bus.regs[WAKE] & bus.regs[EDGE] & 1, 1)
        self.assertEqual(bus.regs[MUX] & 63, 34)
        self.assertEqual(bus.regs[SPI] & (ENABLE_IRQ | 1), 0)
        self.assertTrue(bus.regs[DIRECTION] & 32)
        self.assertEqual(bus.regs[IRQ_CONTROL + 4], 0x70700000)
        for line, name in ((PORT_IRQ, "bus_port_irq"), (DMA_IRQ, "bus_dma_irq")):
            self.assertEqual(bus.read(VECTORS + 4 * line, "I"), (bus.symbols[name],))

    def test_spi_clock_sources(self):
        bus = self.bus
        for system, peripheral, timer in ((192, 64, 24), (120, 40, 20), (96, 32, 16)):
            bus.write(CLOCKS, "III", system * 1000000, peripheral * 1000000, timer * 1000000)
            self.assertEqual(bus.call("spi_set_rate", 1, 4000000), 0)
            self.assertEqual(bus.regs[SPI + 4], peripheral // 4 - 1)

    def test_spi_clock_lookup_order(self):
        bus = self.bus
        base = bus.symbols["literals"]
        reads = []

        def compare(left, right, *_):
            reads.append((left - base, right - base))
            return bus.strcmp(left, right)

        bus.hook(STRCMP, compare)
        self.assertEqual(bus.call("spi_set_rate", 1, 4000000), 0)
        self.assertEqual(reads, [(72, offset) for offset in (80, 68, 168, 240, 0, 72)])

    def test_clock_and_route(self):
        bus = self.bus
        self.assertEqual(bus.regs[SPI + 4], 7)
        self.assertEqual(bus.regs[SPI], 0xAA)
        self.assertEqual(bus.regs[0x1E511C], 1 << 4)
        self.assertEqual(bus.call("spi_open", 2), 0)
        self.assertEqual(bus.regs[LED_SPI + 4], 5)
        self.assertEqual(bus.regs[LED_SPI], 0xA9)
        self.assertEqual(bus.regs[0x1E504C] & (1 << 10), 1 << 10)
        bus.write(CLOCKS + 4, "I", 5999999)
        self.assertEqual(bus.call("spi_set_rate", 1, 6000000), (-22 & 0xFFFFFFFF))
        self.assertEqual(bus.regs[SPI + 4], 7)

    def test_spi_divider(self):
        bus = self.bus
        # SPI uses the peripheral clock and truncates a fractional divider.
        # An invalid rate must leave the last programmed divider untouched.
        for device, port in enumerate((SPI - 0x100, SPI, LED_SPI)):
            for clock, rate in ((48000000, 7000000), (8000000, 8000000), (7999999, 8000000)):
                with self.subTest(device=device, clock=clock, rate=rate):
                    bus.write(CLOCKS, "III", 96000000, clock, 24000000)
                    bus.regs[port + 4] = 123
                    bus.io.clear()
                    status = bus.call("spi_set_rate", device, rate)
                    if clock < rate:
                        self.assertEqual(status, -22 & 0xFFFFFFFF)
                        self.assertEqual(bus.regs[port + 4], 123)
                        self.assertFalse(bus.io)
                    else:
                        self.assertEqual(status, 0)
                        self.assertEqual(bus.regs[port + 4], clock // rate - 1)
                        self.assertEqual(len(bus.io), 1)

    def test_roundtrip(self):
        bus = self.bus
        bus.select(True)
        self.assertEqual(bus.phase, 1)
        self.assertTrue(bus.regs[SPI] & RECEIVE)
        self.assertEqual((bus.regs[ADDRESS], bus.regs[COUNT]), (RX, 32))
        for byte in packet(0x23, b"\x28\x72\x82"):
            bus.clock(byte)
        self.assertEqual(bus.phase, 2)
        self.assertFalse(bus.regs[SPI] & RECEIVE)
        self.assertEqual((bus.regs[ADDRESS], bus.regs[COUNT]), (TX, 32))
        self.assertEqual(bus.cpu.peek(RX, 32), bytes(32))
        self.assertEqual(bytes(bus.clock(0) for _ in range(32)), packet(0x23, b"\x05\x36"))
        self.assertEqual(bus.phase, 0)
        bus.select(False)
        self.assertEqual(bus.cpu.get_reg("irq_entries"), 4)
        self.assertEqual(bus.transaction(), packet(0x24, b"\x33"))
        self.assertEqual(bus.cpu.get_reg("irq_entries"), 7)

    def test_bad_sync_aborts_but_bad_sum_yields_zeroes(self):
        bus = self.bus
        for index in (0, 1, 3, 31):
            request = bytearray(packet(0x23))
            request[index] ^= 1
            self.assertEqual(bus.transaction(request), b"" if index < 2 else bytes(32))

    def test_early_deselect(self):
        bus = self.bus
        for n in range(1, 64):
            bus.select(True)
            for byte in (packet(0x24) + bytes(32))[:n]:
                bus.clock(byte)
            bus.select(False)
            self.assertEqual(bus.remaining, 0)
            self.assertEqual(bus.phase, 0)
            self.assertTrue(bus.regs[DIRECTION] & 32)
        self.assertEqual(bus.transaction(packet(0x22)), packet(0x22, b"\x01"))

    def test_disabled_callbacks(self):
        bus = self.bus
        bus.write(CONTROLLER + 260, "II", 0, 0)
        bus.cpu.poke(TX, b"?" * 32)
        self.assertEqual(bus.transaction(), b"?" * 32)
        self.assertEqual(bus.transaction(packet(0x23)), bytes(32))

    def test_spurious(self):
        bus = self.bus
        bus.write(PHASE, "I", 3)
        bus.irq(DMA_IRQ, False)
        bus.irq(PORT_IRQ, False)
        self.assertEqual(bus.phase, 3)
        bus.irq(DMA_IRQ)
        self.assertEqual(bus.phase, 0)


if __name__ == "__main__":
    unittest.main()
