"""Drive the actual port and SPI interrupt vectors without a factory image."""

import pytest

from addresses import at
from board import PORTS, RX, TX, controller, packet
from bus import (ACK, ADDRESS, CLOCKS, COUNT, DIRECTION, DMA_IRQ, EDGE, ENABLE_IRQ, LED_SPI, MUX,
                 PENDING, PHASE, PORT_IRQ, RECEIVE, SPI, STATUS, WAKE, Bus)
from machine import IRQ_CONTROL, STRCMP, VECTORS


@pytest.fixture
def bus(elf):
    bus = Bus(elf=elf)
    bus.start()
    return bus


def test_start(bus):
    assert bus.regs[WAKE] & bus.regs[EDGE] & 1 == 1
    assert bus.regs[MUX] & 63 == 34
    assert bus.regs[SPI] & (ENABLE_IRQ | 1) == 0
    assert bus.regs[DIRECTION] & 32
    assert bus.regs[IRQ_CONTROL + 4] == 0x70700000
    for line, name in ((PORT_IRQ, "port_wkup_irq_fun"), (DMA_IRQ, "bus_dma_irq")):
        assert bus.read(VECTORS + 4 * line, "I") == (bus.symbols[name],)


def test_chip_select_edges(bus):
    # Start and abort two requests. Only the pin transitions drive the handler.
    pull_up, pull_down = DIRECTION + 8, DIRECTION + 12
    for active in (True, False, True, False):
        bus.io.clear()
        bus.irq(PORT_IRQ, pending=False)
        assert bus.io == [("read", STATUS, 0)]
        bus.select(active)
        assert bus.phase == int(active)
        assert sum(op[:2] == ("write", ACK) for op in bus.io) == 2
        assert bool(bus.regs[EDGE] & 1) == (not active)
        assert bool(bus.regs[pull_up] & 4) == (not active)
        assert bool(bus.regs[pull_down] & 4) == active


@pytest.mark.parametrize("trigger, edges", [(0, (0, 0, 0)), (1, (1, 1, 1)), (2, (1, 0, 1))])
def test_port_without_callback(elf, trigger, edges):
    # An independent PA1 input must change its own pulls, even without a client.
    port = Bus(elf=elf)
    port.call("port_wkup_interrupt_init", 1, trigger, 0)
    assert port.regs[MUX] & 63 == 1
    pull_up, pull_down = PORTS[0] + 12, PORTS[0] + 16
    for index, falling in enumerate(edges):
        if index:
            port.io.clear()
            port.irq(PORT_IRQ)
            assert sum(op[:2] == ("write", ACK) for op in port.io) == (2 if trigger == 2 else 1)
        assert port.regs[EDGE] & 1 == falling
        assert bool(port.regs[pull_up] & 2) == falling
        assert bool(port.regs[pull_down] & 2) != falling


def test_port_keeps_callback(bus):
    # The SDK permits changing the trigger without registering the client again.
    bus.call("port_wkup_interrupt_init", 34, 1, 0)
    bus.select(True)
    assert bus.phase == 1
    assert bus.regs[SPI] & RECEIVE
    assert bus.regs[EDGE] & 1


def test_spi_clock_sources(bus):
    for system, peripheral, timer in ((192, 64, 24), (120, 40, 20), (96, 32, 16)):
        bus.write(CLOCKS, "III", system * 1000000, peripheral * 1000000, timer * 1000000)
        assert bus.call("spi_set_baud", 1, 4000000) == 0
        assert bus.regs[SPI + 4] == peripheral // 4 - 1


def test_spi_send_byte(bus):
    # A polled transfer must use the selected port and keep its interrupt setting.
    bus.regs[SPI] = RECEIVE | ENABLE_IRQ | PENDING
    assert bus.call("spi_send_byte", 1, 0xA5) == 0
    assert bus.regs[SPI + 8] == 0xA5
    assert bus.regs[SPI] == ENABLE_IRQ


def test_spi_clock_lookup_order(bus):
    reads = []

    def compare(left, right, *_):
        reads.append((bus.text(left), bus.text(right)))
        return bus.strcmp(left, right)

    bus.hook(STRCMP, compare)
    assert bus.call("spi_set_baud", 1, 4000000) == 0
    assert reads == [(b"spi", name) for name in (b"sys", b"lsb", b"uart", b"timer", b"sd", b"spi")]


def test_clock_and_route(bus):
    assert bus.regs[SPI + 4] == 7
    assert bus.regs[SPI] == 0xAA
    assert bus.regs[0x1E511C] == 1 << 4
    assert bus.call("spi_open", 2) == 0
    assert bus.regs[LED_SPI + 4] == 5
    assert bus.regs[LED_SPI] == 0xA9
    assert bus.regs[0x1E504C] & (1 << 10) == 1 << 10
    bus.write(at("peripheral_rate"), "I", 5999999)
    assert bus.call("spi_set_baud", 1, 6000000) == -22 & 0xFFFFFFFF
    assert bus.regs[SPI + 4] == 7


@pytest.mark.parametrize("output_only", [True, False])
def test_spi2_board_pins(bus, output_only):
    # SPI2 A normally leaves PB8 and PB9 for M6 and Y. A board with no
    # reservation gets all three pins, including the input and clock.
    if not output_only:
        bus.write(bus.symbols["spi_output_only_group"] + 2, "B", 0)
    direction, digital, pull_up, pull_down = (PORTS[1] + i for i in (4, 8, 12, 16))
    miso, clock, mosi = 1 << 8, 1 << 9, 1 << 10
    bus.regs[direction] = clock | mosi
    bus.regs[digital] = 0
    bus.regs[pull_up] = bus.regs[pull_down] = miso | clock | mosi
    assert bus.call("spi_open", 2) == 0
    reserved = (miso | clock) if output_only else 0
    assert bus.regs[direction] == (clock if output_only else miso)
    assert bus.regs[digital] == (mosi if output_only else miso | clock | mosi)
    assert bus.regs[pull_up] == bus.regs[pull_down] == reserved

    # The driver probe also links the otherwise unused shutdown path.
    if "spi_close" in bus.symbols:
        bus.call("spi_close", 2)
        assert bus.regs[direction] == (clock | mosi if output_only else miso | clock | mosi)
        assert bus.regs[digital] == 0
        assert bus.regs[pull_up] == bus.regs[pull_down] == reserved


def test_spi_divider(bus, subtests):
    # SPI uses the peripheral clock and truncates a fractional divider.
    # An invalid rate must leave the last programmed divider untouched.
    for device, port in enumerate((SPI - 0x100, SPI, LED_SPI)):
        for clock, rate in ((48000000, 7000000), (8000000, 8000000), (7999999, 8000000)):
            with subtests.test(device=device, clock=clock, rate=rate):
                bus.write(CLOCKS, "III", 96000000, clock, 24000000)
                bus.regs[port + 4] = 123
                bus.io.clear()
                status = bus.call("spi_set_baud", device, rate)
                if clock < rate:
                    assert status == -22 & 0xFFFFFFFF
                    assert bus.regs[port + 4] == 123
                    assert not bus.io
                else:
                    assert status == 0
                    assert bus.regs[port + 4] == clock // rate - 1
                    assert len(bus.io) == 1


def test_roundtrip(bus):
    bus.select(True)
    assert bus.phase == 1
    assert bus.regs[SPI] & RECEIVE
    assert (bus.regs[ADDRESS], bus.regs[COUNT]) == (bus.at(RX), 32)
    for byte in packet(0x23, b"\x28\x72\x82"):
        bus.clock(byte)
    assert bus.phase == 2
    assert not bus.regs[SPI] & RECEIVE
    assert (bus.regs[ADDRESS], bus.regs[COUNT]) == (bus.at(TX), 32)
    assert bus.load(RX, 32) == bytes(32)
    assert bytes(bus.clock(0) for _ in range(32)) == packet(0x23, b"\x05\x36")
    assert bus.phase == 0
    bus.select(False)
    assert bus.cpu.get_reg("irq_entries") == 4
    assert bus.transaction() == packet(0x24, b"\x33")
    assert bus.cpu.get_reg("irq_entries") == 7


def test_bad_sync_aborts_but_bad_sum_yields_zeroes(bus):
    for index in (0, 1, 3, 31):
        request = bytearray(packet(0x23))
        request[index] ^= 1
        assert bus.transaction(request) == (b"" if index < 2 else bytes(32))


def test_early_deselect(bus):
    for n in range(1, 64):
        bus.select(True)
        for byte in (packet(0x24) + bytes(32))[:n]:
            bus.clock(byte)
        bus.select(False)
        assert bus.remaining == 0
        assert bus.phase == 0
        assert bus.regs[DIRECTION] & 32
    assert bus.transaction(packet(0x22)) == packet(0x22, b"\x01")


def test_disabled_callbacks(bus):
    for callback in ("report", "receive"):
        bus.write(controller(callback), "I", 0)
    bus.store(TX, b"?" * 32)
    assert bus.transaction() == b"?" * 32
    assert bus.transaction(packet(0x23)) == bytes(32)


def test_spurious(bus):
    bus.write(PHASE, "I", 3)
    bus.irq(DMA_IRQ, False)
    bus.irq(PORT_IRQ, False)
    assert bus.phase == 3
    bus.irq(DMA_IRQ)
    assert bus.phase == 0
