"""Clock selection, sub-slot borrow and receive window limits in sniff mode."""

from itertools import product

from diff_classic_clock import CLOCK, STATE
from diff_exchange import FRAMES
from diff_le import POWER
from diff_sniff import DATA, LINKS, setup
from machine import require

WINDOW = 0x1C0028


def compare(elf, app):
    pair = setup(elf, app)
    pair.windows += ((POWER+60, 4),)
    pair.call("radio_sniff_init", 0x1E21DCC)
    require(pair.factory.read(STATE+8, "I") == (0x2990,), "Default window settings")
    require(pair.factory.read(0x2990, "4HB") == (480, 160, 100, 140, 0), "Window sizes")
    pair.windows += ((0x2990, 10),)
    other = LINKS+320
    for cpu in pair.both:
        cpu.write(STATE+8, "I", DATA)
        cpu.regs[CLOCK] = 0x1234567
    require(pair.call("radio_native_clock", 0x1E21FF0, result=True) == 0x1234567, "Radio clock")
    for link in (LINKS, other):
        pair.call("list_add_tail", 0x1E0E274, link, STATE)
    for slave, offset, window in product((0, 8), (0, 11, 624, 0x4000, 0xffff), (0, 0x31, 0xffff)):
        for cpu in pair.both:
            cpu.write(LINKS+39, "B", slave)
            cpu.write(FRAMES+16, "H", window)
            cpu.write(FRAMES+48, "I", (offset << 16) + window)
            cpu.write(FRAMES+56, "H", offset)
        bits = pair.call("radio_bit_offset", 0xCAE, LINKS, result=True)
        correction = ((window >> 1) & 0x7ff) - 16 if slave else 0
        expected = (offset + correction + 32768) % 65536 - 32768
        require(bits == (expected & 0xffffffff), "Signed sub-slot offset")
        pair.call("radio_clock_offset", 0xC9C, LINKS, result=True)

    def action(code):
        return pair.call("radio_sniff_window", 0x1E21E4C, LINKS, code, result=True)

    for policy, clock, slave, enabled, peer in product(range(3), (0, 2), (0, 8), (0, 8), (0, 8)):
        for cpu in pair.both:
            cpu.write(LINKS+39, "B", slave)
            cpu.write(LINKS+43, "B", 0)
            cpu.write(LINKS+23, "B", 0)
            cpu.write(other+43, "B", peer)
            cpu.write(POWER+60, "BBB", 1, 0, clock)
            cpu.write(DATA, "4HB", 84, 1330, 1250, 28, policy)
            cpu.write(FRAMES+56, "H", 12)
            cpu.write(FRAMES+48, "I", 0x7fffffe)
            cpu.regs[WINDOW] = 512
        action(5)
        if enabled:
            action(1)
        action(2)
        for _ in range(5):
            action(3)
        action(4)
        action(6)
        require(pair.factory.read(LINKS+43, "B")[0] & 3 == 1, "Awake")
    return pair.results()
