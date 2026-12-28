"""Page and page scan frames while swapping roles on an existing piconet."""

from itertools import product

from diff_classic_clock import CLOCK, SLOTS, fire
from diff_discovery import ALARM, DATA, INFO, DiscoveryPort
from diff_exchange import BASE, EXCHANGE
from diff_lmp_release import connected
from diff_sniff import FIRST
from machine import require


class ScanPort(DiscoveryPort):
    window_change = None

    def run(self, count):
        if self.window_change is None:
            return super().run(count)
        steps = super().run(1)
        address, value = self.window_change
        if self.read(address, "H") == (80,):
            self.write(address, "H", value)
            self.window_change = None
        return steps


def compare(elf, app):
    pair, link = connected(elf, app, ScanPort)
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

    # The exchange frame is shared. Replace the published scan window
    # before the radio worker reads it back to compute the slot borrow.
    for width, delta in ((0, 5), (9, 1), (10, 0), (11, 0), (12, -1), (0x100a, 0)):
        for cpu in pair.both:
            cpu.write(frame+16, "H", 0)
            cpu.window_change = frame+16, width
        pair.call("radio_role_scan", 0x1E23312, link, 104, budget=50000)
        for cpu in pair.both:
            require(cpu.window_change is None, "Published scan window")
            require(cpu.read(link+50, "h") == (delta,), "Scan window after resampling")
            require(cpu.read(frame+56, "H") == (delta % 625,), "Scan phase within slot")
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
    counts, coverage = pair.results()

    # Page and page scan first allocate a request, then a 12-byte
    # owner. Leave room for neither, or for the request alone. Both
    # failures reach the same assertion before the frame is published.
    from diff_classic_faults import halt
    from diff_lmp_release import DecoderPort

    pool = 0xA95C
    for name, entry, size in (("radio_role_scan", 0x1E23312, 124),
                              ("radio_role_page", 0x1E2340C, 116)):
        for remaining in (0, size):
            pair, link = connected(elf, app, DecoderPort)
            free = pair.call("buffer_largest", 0x1E2AF84, pool, result=True)
            # A split leaves a second 28-byte buffer header.
            reserve = free - (remaining + 28 if remaining else 0)
            require(reserve > 0 and pair.call("bt_malloc", 0x1E1C952, reserve, result=True),
                    "Reserve the transmit pool")
            require(pair.call("buffer_largest", 0x1E2AF84, pool, result=True) == remaining,
                    "Free transmit capacity")
            frame, = pair.factory.read(link+228, "I")
            before = pair.factory.load(frame, 180)
            for cpu in pair.both:
                cpu.observe_call(cpu.symbols.get("bt_malloc", 0x1E1C952),
                                 lambda n, *_, m=cpu: m.events.append(n))
            halt(pair, name, entry, link, 0)
            for cpu in pair.both:
                require(cpu.events == ([size, 12] if remaining else [size]), "Role allocations")
                require(cpu.read(link+272, "I") == (0,) and cpu.load(frame, 180) == before,
                        "Failed role change modified the frame")
            extra, visited = pair.results()
            counts.update(extra)
            coverage.update(visited)

    # The reset procedure requires all ordinary ACL links to have been
    # released first. A role command likewise requires a matching peer.
    for resetting in (False, True):
        pair, link = connected(elf, app, DecoderPort)
        if resetting:
            halt(pair, "classic_reset", 0x1E20624)
        else:
            peer = pair.factory.load(link+187, 6)
            for cpu in pair.both:
                cpu.store(DATA, bytes(value ^ 0xFF for value in peer) + bytes(1))
            halt(pair, "classic_link_policy", 0x1E203D6, 0x080B, DATA)
        require(pair.factory.read(FIRST+88, "H") == (8,) and
                pair.factory.read(FIRST+116, "I") == (link,), "Retain the active ACL link")
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)
    return counts, coverage


def compare_timing(elf, app):
    pair, link = connected(elf, app)
    pair.call("lmp_role_open", 0x1E1CF7E, FIRST)
    change, = pair.factory.read(FIRST+132, "I")
    pair.windows += ((change, 20),)
    require(pair.factory.load(change, 20) == bytes(12)+b"\xff\xff"+bytes(6),
            "Role change starts with two unassigned timers")
    pair.call("lmp_role_open", 0x1E1CF7E, FIRST)
    require(pair.factory.read(FIRST+132, "I") == (change,), "Reuse the pending role change")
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
        # The slave link clock leads the native clock by one slot here.
        if role:
            expected = lead if lead > 1 else 3
        else:
            expected = lead-2 if lead > 2 else 2
        require(when == now+expected, "Switch deadline in the old master's clock")
        require((timeout != 255) == (expected >= 7), "Immediate or timed preparation")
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

    # Publish a different switch instant during the native clock sample.
    for cpu in pair.both:
        cpu.regs[CLOCK] = 100
        cpu.write(FIRST+42, "B", 0)
        cpu.write(change+4, "I", 130)
        cpu.write(change+12, "BB", timer, 255)

        def replace(address, width, write, value, cpu=cpu):
            if address == CLOCK and not write and cpu.read(FIRST+132, "I") == (change,):
                cpu.store(DATA, cpu.load(change, 20))
                cpu.write(DATA+4, "I", 180)
                cpu.write(FIRST+132, "I", DATA)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(replace)
    pair.call("lmp_switch_schedule", 0x1E1EF70, FIRST)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.regs[SLOTS+4+4*timer] == 178, "Updated instant before switch scheduling")
        cpu.write(FIRST+132, "I", change)
    pair.call("lmp_role_close", 0x1E1E10C, FIRST)
    require(pair.factory.read(FIRST+132, "I") == (0,), "Release role change after both timers")
    return pair.results()
