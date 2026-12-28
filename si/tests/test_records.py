"""Read the Switch calibration pages using the host's field widths."""

from addresses import field, size
from board import controller
from records import FACTORY, USER, Records


def axes(raw):
    word = int.from_bytes(raw, "little")
    return word & 4095, word >> 12


def test_defaults(elf):
    si = Records(elf=elf)
    si.records.update({122: bytes(size("SwitchFactory")), 125: bytes(16)})
    si.call("switch_load_calibration")
    for offset in (0x10, 0x1B, 0x26):
        assert si.read(USER + offset, "H") == (0xA1B2,)
    assert si.read(controller("switch_factory.sensors"), "12h") == (
        0, 0, 0, 16384, 16384, 16384, 0, 0, 0, 15232, 15232, 15232)
    for name, length in (("sensors", 24), ("left", 9), ("right", 9)):
        user = si.load(controller(f"switch_user.calibration.{name}"), length)
        assert user == si.load(controller(f"switch_factory.{name}"), length), name
    for index, value in enumerate((2047, 2048, 2048, 2048, 2048, 2047)):
        assert axes(si.load(controller("switch_factory.left") + 3 * index, 3)) == (value, value)
    assert si.read(controller("switch_factory.horizontal"), "3h") == (-688, 0, 4038)


def test_palette(elf):
    si = Records(elf=elf)
    colors = bytes(range(13))
    si.records[125] = b"\x35" + colors + bytes(2)
    page, palette = field("SwitchFactory.horizontal"), field("SwitchFactory.colors")
    for marker in (0x0050, 0xFD00, 0xFD50):
        raw = bytearray(size("SwitchFactory"))
        raw[page:page+2] = marker.to_bytes(2, "little")
        si.records[122] = raw
        si.call("switch_load_calibration")
        raw[palette:palette+13] = colors
        assert si.load(FACTORY, size("SwitchFactory")) == raw
