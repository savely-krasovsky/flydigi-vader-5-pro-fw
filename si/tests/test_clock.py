"""Look up the BR23 clocks by name, which only the component link calls."""

import pytest

from bus import CLOCKS, Bus
from machine import STRCMP

pytestmark = pytest.mark.component

NAME = 0x18000
UNKNOWN = -22 & 0xffffffff


@pytest.fixture
def bus(elf):
    bus = Bus(elf=elf)
    bus.start()
    return bus


def rate(bus, name):
    bus.store(NAME, name.encode() + b"\0")
    return bus.call("clock_rate", NAME)


@pytest.mark.parametrize("expected, names", [
    (192000000, ("sys",)), (24000000, ("timer", "uart")),
    (64000000, ("lsb", "spi", "adc", "sd", "plnk", "mcpwm")), (UNKNOWN, ("UART", "sys1", ""))])
def test_clock_names(bus, expected, names):
    bus.write(CLOCKS, "III", 192000000, 64000000, 24000000)
    assert {name: rate(bus, name) for name in names} == dict.fromkeys(names, expected)


def test_clock_lookup_order(bus):
    # A miss walks all nine BR23 names, including UART and PLNK
    # immediately after the short PIN. Each hit ends the walk.
    names = ("sys", "lsb", "uart", "timer", "sd", "spi", "adc", "mcpwm", "plnk")
    offsets = (80, 68, 168, 240, 0, 72, 76, 234, 173)
    base = bus.at("literals")
    reads = []

    def compare(left, right, *_):
        reads.append(right - base)
        return bus.strcmp(left, right)

    bus.hook(STRCMP, compare)
    for count, name in enumerate((*names, "missing"), 1):
        reads.clear()
        rate(bus, name)
        assert reads == list(offsets[:count]), name
