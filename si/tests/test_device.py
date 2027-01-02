"""Device nodes in the source-built SI images."""

from addresses import at, field
from charger_start import BOARD_CHARGER, ONLINE, ChargerStart


def test_registry(elf):
    si = ChargerStart(elf=elf)
    name, ops, config = si.read(at("device_node_begin"), "3I")
    assert si.load(name, 7) == b"charge\0"
    assert si.read(ops + field("device_operations.init"), "I") == (si.symbols["charge_init"],)
    assert config == si.at(BOARD_CHARGER)
    si.prepare([1] * 20, 9)
    assert si.call("devices_init", budget=30000) == 0
    assert si.read(ONLINE, "BB") == (1, 1)


def test_comparison(si):
    for pattern, result in ((b"a?c", 0), (b"a*", 3), (b"abc?", 4), (b"abc", 0), (b"ac", 2)):
        si.write(0x1D000, "8s8s", b"abc", pattern)
        assert si.call("ASCII_StrCmp", 0x1D000, 0x1D008, 0xffffffff) == result
