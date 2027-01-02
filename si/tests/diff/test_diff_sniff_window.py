"""Clock selection, sub-slot borrow and receive window limits in sniff mode."""

from itertools import product

from addresses import at, field, size
from machine import require
from test_diff_classic_clock import CLOCK, STATE
from test_diff_exchange import radio_frame
from test_diff_sniff import DATA, LINKS, radio_link, setup

WINDOW = 0x1C0028


def test_sniff_window(elf, app):
    pair = setup(elf, app)
    pair.windows += ((at("power", "source"), 4),)
    pair.call("radio_sniff_init")
    for cpu in pair.both:
        require(cpu.read(at("baseband", "window"), "I") == (cpu.at("sniff_window"),),
                "Default window settings")
    require(pair.factory.read(at("sniff_window"), "4HB") == (480, 160, 100, 140, 0), "Window sizes")
    pair.windows += ((at("sniff_window"), size("sniff_window")),)
    other = LINKS+320
    for cpu in pair.both:
        cpu.write(at("baseband", "window"), "I", DATA)
        cpu.regs[CLOCK] = 0x1234567
    require(pair.call("radio_native_clock", result=True) == 0x1234567, "Radio clock")
    for link in (LINKS, other):
        pair.call("list_link_tail", link, STATE)
    for slave, offset, window in product((0, 8), (0, 11, 624, 0x4000, 0xffff), (0, 0x31, 0xffff)):
        for cpu in pair.both:
            cpu.write(radio_link("link_flags"), "B", slave)
            cpu.write(radio_frame("window"), "H", window)
            cpu.write(radio_frame("clock_offset_low"), "I", (offset << 16) + window)
            cpu.write(radio_frame("bit_offset"), "H", offset)
        bits = pair.call("radio_bit_offset", LINKS, result=True)
        correction = ((window >> 1) & 0x7ff) - 16 if slave else 0
        expected = (offset + correction + 32768) % 65536 - 32768
        require(bits == (expected & 0xffffffff), "Signed sub-slot offset")
        pair.call("radio_clock_offset", LINKS, result=True)

    def action(code):
        return pair.call("radio_sniff_window", LINKS, code, result=True)

    for policy, clock, slave, enabled, peer in product(range(3), (0, 2), (0, 8), (0, 8), (0, 8)):
        for cpu in pair.both:
            cpu.write(radio_link("link_flags"), "B", slave)
            cpu.write(radio_link("mode_flags"), "B", 0)
            cpu.write(radio_link("window_count"), "B", 0)
            cpu.write(other + field("RadioLink.mode_flags"), "B", peer)
            cpu.write(at("power", "source"), "BBB", 1, 0, clock)
            cpu.write(DATA, "4HB", 84, 1330, 1250, 28, policy)
            cpu.write(radio_frame("bit_offset"), "H", 12)
            cpu.write(radio_frame("clock_offset_low"), "I", 0x7fffffe)
            cpu.regs[WINDOW] = 512
        action(5)
        if enabled:
            action(1)
        action(2)
        for _ in range(5):
            action(3)
        action(4)
        action(6)
        require(pair.factory.read(radio_link("mode_flags"), "B")[0] & 3 == 1, "Awake")
    # The maximum extension is checked and then applied against a live
    # window register. The final programmed width samples it a third time.
    for cpu in pair.both:
        cpu.write(radio_link("link_flags"), "B", 8)
        cpu.write(radio_link("mode_flags"), "B", 8)
        cpu.write(radio_link("window_count"), "B", 1)
        cpu.write(radio_link("extra_window"), "H", 1050)
        cpu.write(at("power", "source"), "BBB", 2, 0, 2)
        cpu.write(DATA, "4HB", 84, 1330, 1250, 28, 2)
        cpu.write(radio_frame("bit_offset"), "H", 12)
        cpu.write(radio_frame("clock_offset_low"), "I", 0x7fffffe)
        samples = [2200, 1800, 1700]

        def change_window(address, width, write, value, cpu=cpu, samples=samples):
            if address == WINDOW and not write:
                cpu.regs[WINDOW] = samples.pop(0)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(change_window)
    lead = action(3)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    require(lead == 3, "One-slot borrow")
    require(pair.factory.read(radio_link("extra_window"), "H") == (2275,),
            "Resampled extension limit")
    require(pair.factory.read(radio_frame("window"), "H") == (3995,), "Final receive width")
    require(pair.factory.read(radio_frame("bit_offset"), "H") == (0x4019,),
            "Leading edge adjustment")
    require(pair.factory.read(radio_frame("clock_offset_low"), "I") == (0x7ffffff,),
            "Carry into link clock")
    return pair.results()
