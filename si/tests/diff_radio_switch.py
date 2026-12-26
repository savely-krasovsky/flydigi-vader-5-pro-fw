"""Page and page scan frames while swapping roles on an existing piconet."""

from itertools import product

from diff_classic_clock import CLOCK
from diff_discovery import INFO
from diff_lmp_release import connected
from machine import require


def compare(elf, app):
    pair, link = connected(elf, app)
    frame, = pair.factory.read(link+228, "I")
    for index in range(16):
        for cpu in pair.both:
            cpu.write(frame+12, "B", 0xf8 | (index & 1))
        pair.call("radio_set_lt_address", 0x1E2313E, frame, index)
        require(pair.factory.read(frame+12, "B") == (0xf8 | (index & 7),), "LT address bits")

    def release():
        ptr, = pair.factory.read(link+272, "I")
        page, scan = pair.factory.read(ptr+4, "II")
        require(bool(page) != bool(scan), "One role change buffer")
        pair.call("bt_free", 0x1E1E05C, page or scan)
        pair.call("bt_free", 0x1E1E05C, ptr)
        for cpu in pair.both:
            cpu.write(link+272, "I", 0)

    for rx, tx in product((0, 1, 255), repeat=2):
        for cpu in pair.both:
            cpu.write(frame+12, "BBBB", 0x2b, 0, rx, tx)
            cpu.store(INFO+115, bytes.fromhex("12 34 56 78 9a bc"))
        pair.call("radio_role_scan", 0x1E23312, link, 104, budget=50000)
        require(pair.factory.read(link+50, "h") == (-35,), "Window centered on old piconet")
        require(pair.factory.read(frame+56, "H") == (590,), "Sub-slot borrow")
        release()

    for now, before, offset in product((0, 0x7ffffff), (-1, 0, 311, 312), (0, 15, 16, 327, 328, 641, 642)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(frame+12, "BBBBH", 0x2b, 0, 0, offset & 1, 0)
            cpu.write(frame+56, "H", offset)
            cpu.write(link+50, "h", before)
        pair.call("radio_role_page", 0x1E2340C, link, 596, budget=50000)
        require(pair.factory.read(frame+16, "H") == (80,), "Page window")
        release()
    return pair.results()
