"""Power-on banks and the profile upload path from Main."""

import pytest

from addresses import at, size
from board import BUFFER, Board, controller, packet
from bus import ENABLE_IRQ, LED_SPI
from led import Lights

PATTERN = size("Pattern")


@pytest.fixture
def si(elf):
    return Board(elf=elf)


@pytest.fixture
def lights(elf):
    lights = Lights(elf=elf)
    lights.start_leds()
    return lights


def test_prime_timeout(lights):
    limit = (1 << 20) - 1
    lights.delay_reads = limit
    result = lights.call("spi_send_byte", 2, 0, budget=limit * 6 + 5000)
    assert result == -14 & 0xFFFFFFFF
    assert lights.busy_reads == limit
    assert lights.priming


def test_pattern_headers(si):
    for bank in range(22):
        pattern = at("patterns", f"[{bank}]")
        fmt, flags, first, last, interval, brightness, leds = si.read(pattern + 1, "7B")
        assert (fmt, first, leds) == (3, 0, 10)
        assert last < 10
        si.call("animation_loop", bank)
        assert (si.read(controller("playback"), "BBHBB")
                == (first, last, interval * 10, brightness, flags))
        assert si.load(controller("active_pattern"), PATTERN) == si.load(pattern, PATTERN)


def test_successor(si):
    si.call("animation_select", 1, 1)
    si.call("animation_loop", 4)
    si.call("animation_loop", 7)
    assert si.read(controller("bank"), "2B") == (1, 7)
    assert si.read(controller("bank_pending"), "B") == (1,)
    assert si.read(controller("phase"), "I") == (1,)


def test_replace_profile(si):
    data = si.load(at("patterns", "[4]"), PATTERN)
    for index, start in enumerate(range(0, PATTERN, 24)):
        part = data[start:start + 24]
        chunk = bytes([index, 14, len(part)]) + part
        assert si.transfer(packet(0x31, chunk)) == packet(0x31, bytes([index]))
    assert si.load(at("patterns"), PATTERN) == data
    assert si.load(controller("active_pattern"), PATTERN) == data
    assert si.read(controller("playback"), "BBHBB") == (0, 1, 30, 20, 0)


def test_strip_order(lights):
    lights.write(controller("playback"), "BBHB", 0, 9, 10, 100)
    lights.write(controller("animation_tick"), "H", 3)
    lights.store(controller("blend_start"), bytes([0, 255, 7]) * 10)
    lights.store(controller("blend_end"), bytes([255, 0, 7]) * 10)
    lights.call("render_tick")
    assert lights.load(controller("rendered"), 30) == bytes([76, 179, 7]) * 10
    assert lights.load(controller("leds"), 30) == bytes([179, 76, 7]) * 10
    assert lights.regs[LED_SPI] & ENABLE_IRQ
    assert lights.tokens == 0
    lights.finish_leds()
    assert not lights.regs[LED_SPI] & ENABLE_IRQ
    assert lights.tokens == 1


def test_direct_color_bits(lights):
    for channel in range(256):
        colors = bytes((channel + i) & 255 for i in range(30))
        lights.store(BUFFER, colors)
        lights.call("led_upload", BUFFER, 30)
        expected = bytes(0xFC if b == "1" else 0xC0 for x in colors for b in f"{x:08b}")
        assert lights.waveform == expected + b"\0"
        lights.finish_leds()


def test_dock_takes_over(lights):
    lights.write(at("board", "display.mode"), "B", 4)
    lights.call("render_tick")
    assert lights.waveform is None
    assert lights.read(controller("animation_tick"), "H") == (0,)


def test_rollover(lights):
    lights.call("animation_select", 1, 1)
    lights.call("animation_loop", 4)
    lights.write(controller("playback"), "BBH", 7, 7, 1)
    lights.call("render_tick")
    assert lights.read(controller("phase"), "I") == (2,)
    lights.finish_leds()
    lights.call("render_tick")
    assert lights.read(controller("bank"), "B") == (4,)
    assert lights.read(controller("animation_mode"), "II") == (0, 0)
    assert lights.read(controller("bank_pending"), "B") == (0,)
