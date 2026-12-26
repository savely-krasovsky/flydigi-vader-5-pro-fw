"""Page and page scan frames while swapping roles on an existing piconet."""

from itertools import product

from diff_classic_clock import CLOCK, SLOTS, fire
from diff_discovery import ALARM, INFO
from diff_exchange import BASE, EXCHANGE
from diff_lmp_release import connected
from diff_sniff import FIRST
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
            cpu.write(frame+92, "BB", 0x81, 0x41)
            cpu.reads[BASE] = [EXCHANGE+i*4 for i in range(4)]
            cpu.regs[CLOCK] = 0x7fffff0
            cpu.store(INFO+115, bytes.fromhex("12 34 56 78 9a bc"))
        pair.call("radio_role_scan", 0x1E23312, link, 104, budget=50000)
        require(pair.factory.read(link+50, "h") == (-35,), "Window centered on old piconet")
        require(pair.factory.read(frame+56, "H") == (590,), "Sub-slot borrow")
        change, = pair.factory.read(link+272, "I")
        scan, = pair.factory.read(change+8, "I")
        offset = scan + 31 - EXCHANGE
        require(pair.factory.read(frame+80, "HH") == (offset, offset-4), "LMP scan buffers")
        require(pair.factory.read(frame+28, "HH") == (offset-8, offset-12), "ACL scan buffers")
        banks = (0x80, 0x41) if rx & 1 else (0x81, 0x40)
        require(pair.factory.read(frame+92, "BB") == banks, "Only the opposite bank is armed")
        require(pair.factory.regs[ALARM] == 0x8000010, "Alarm retains the clock carry")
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

    # Latching the train clock can span an exchange-frame reassignment.
    # The phase and page window still refer to the original frame.
    other = pair.call("radio_frame_alloc", 0x1E21888, result=True)
    require(other and other != frame, "Distinct exchange frames")
    for cpu in pair.both:
        cpu.write(frame+16, "H", 8)
        cpu.write(frame+56, "H", 0)
        cpu.write(other+16, "H", 16)
        cpu.write(other+56, "H", 100)
        cpu.write(link+50, "h", 0)

        def switch(address, width, write, value, cpu=cpu):
            if address == CLOCK and not write:
                cpu.write(link+228, "I", other)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    pair.call("radio_role_page", 0x1E2340C, link, 596, budget=50000)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    require(pair.factory.read(link+228, "I") == (other,), "Frame changed on the clock read")
    require(pair.factory.read(link+50, "h") == (-12,), "Original signed offset")
    require(pair.factory.read(frame+56, "H") == (613,), "Correct the original phase")
    require(pair.factory.read(other+56, "H") == (100,), "Preserve the replacement phase")
    release()
    return pair.results()


def compare_timing(elf, app):
    pair, link = connected(elf, app)
    pair.call("lmp_role_open", 0x1E1CF7E, FIRST)
    change, = pair.factory.read(FIRST+132, "I")
    pair.windows += ((change, 20),)
    timer = pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    for role, now, lead in product((0, 1), (20, 0x7fffff0), (-3, 0, 1, 2, 5, 6, 8, 9, 120)):
        instant = (now + lead) & 0x7ffffff
        for cpu in pair.both:
            cpu.write(FIRST+42, "B", role)
            cpu.write(link+39, "B", role << 3)
            cpu.regs[CLOCK] = now
            cpu.write(change+4, "I", instant)
            cpu.write(change+12, "BB", timer, 255)
        pair.call("lmp_switch_schedule", 0x1E1EF70, FIRST, budget=40000)
        timeout, = pair.factory.read(change+13, "B")
        when = pair.factory.regs[SLOTS+4+4*timer]
        if timeout != 255:
            before = pair.factory.regs[SLOTS+4+4*timeout]
            require(when-before == 2, "Prepare two slots before switching")
            fire(pair, before & 0x7ffffff, 1 << timeout)
        require(pair.factory.read(change+13, "B") == (255,), "Preparation timer released")
        if lead == 120:
            fire(pair, when & 0x7ffffff, 1 << timer)
            switch, = pair.factory.read(link+272, "I")
            page, scan = pair.factory.read(switch+4, "II")
            require(bool(page) == bool(role) and bool(scan) != bool(role), "New role procedure")
            require(pair.factory.read(change, "I") == (FIRST,), "Switch context saved")
            pair.call("bt_free", 0x1E1E05C, page or scan)
            pair.call("bt_free", 0x1E1E05C, switch)
            for cpu in pair.both:
                cpu.write(link+272, "I", 0)
            timer = pair.call("slot_timer_allocate", 0x1E21C0A, result=True)
    return pair.results()
