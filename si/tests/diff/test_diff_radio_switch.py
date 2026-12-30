"""Page and page scan frames while swapping roles on an existing piconet."""

from itertools import product

from addresses import at, field, size
from machine import require
from test_diff_classic_clock import CLOCK, SLOTS, fire
from test_diff_classic_faults import halt
from test_diff_discovery import ALARM, DATA, DiscoveryPort
from test_diff_exchange import BASE, EXCHANGE
from test_diff_lmp_release import connected
from test_diff_sniff import FIRST, classic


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


def test_radio_switch(elf, app):
    pair, link = connected(elf, app, ScanPort)
    frame = pair.read_pointer(link + field("RadioLink.frame"))
    for index in range(16):
        for cpu in pair.both:
            cpu.write(frame + field("RadioFrame.mode"), "B", 0xf8 | (index & 1))
        pair.call("radio_set_lt_address", frame, index)
        require(pair.factory.read(frame + field("RadioFrame.mode"), "B") == (0xf8 | (index & 7),),
                "LT address bits")

    def release():
        ptr = pair.read_pointer(link + field("RadioLink.role_switch"))
        page = pair.read_pointer(ptr + field("RadioRoleSwitch.page"))
        scan = pair.read_pointer(ptr + field("RadioRoleSwitch.scan"))
        require(bool(page) != bool(scan), "One role change buffer")
        pair.call("bt_free", page or scan)
        pair.call("bt_free", ptr)
        for cpu in pair.both:
            cpu.write(link + field("RadioLink.role_switch"), "I", 0)

    for rx, tx in product((0, 1, 255), repeat=2):
        for cpu in pair.both:
            cpu.write(frame + field("RadioFrame.mode"), "BBBB", 0x2b, 0, rx, tx)
            cpu.write(frame + field("RadioFrame.rx_control"), "BB", 0x81, 0x41)
            cpu.reads[BASE] = [EXCHANGE+i*4 for i in range(4)]
            cpu.regs[CLOCK] = 0x7fffff0
            cpu.store(at("hci_info", "address"), bytes.fromhex("12 34 56 78 9a bc"))
        pair.call("radio_role_scan", link, 104, budget=50000)
        require(pair.factory.read(link + field("RadioLink.last_bit_offset"), "h") == (-35,),
                "Window centered on old piconet")
        require(pair.factory.read(frame + field("RadioFrame.bit_offset"), "H") == (590,),
                "Sub-slot borrow")
        change = pair.read_pointer(link + field("RadioLink.role_switch"))
        scan = pair.read_pointer(change + field("RadioRoleSwitch.scan"))
        offset = scan + 31 - EXCHANGE
        require(pair.factory.read(frame + field("RadioFrame.lmp_rx_pointer"), "HH") ==
                (offset, offset-4), "LMP scan buffers")
        require(pair.factory.read(frame + field("RadioFrame.rx_pointer"), "HH") ==
                (offset-8, offset-12), "ACL scan buffers")
        banks = (0x80, 0x41) if rx & 1 else (0x81, 0x40)
        require(pair.factory.read(frame + field("RadioFrame.rx_control"), "BB") == banks,
                "Only the opposite bank is armed")
        require(pair.factory.regs[ALARM] == 0x8000010, "Alarm retains the clock carry")
        release()

    # The exchange frame is shared. Replace the published scan window
    # before the radio worker reads it back to compute the slot borrow.
    for width, delta in ((0, 5), (9, 1), (10, 0), (11, 0), (12, -1), (0x100a, 0)):
        for cpu in pair.both:
            cpu.write(frame + field("RadioFrame.window"), "H", 0)
            cpu.window_change = frame + field("RadioFrame.window"), width
        pair.call("radio_role_scan", link, 104, budget=50000)
        for cpu in pair.both:
            require(cpu.window_change is None, "Published scan window")
            require(cpu.read(link + field("RadioLink.last_bit_offset"), "h") == (delta,),
                    "Scan window after resampling")
            require(cpu.read(frame + field("RadioFrame.bit_offset"), "H") == (delta % 625,),
                    "Scan phase within slot")
        release()

    for now, before, offset in product((0, 0x7ffffff), (-1, 0, 311, 312),
                                       (0, 15, 16, 327, 328, 641, 642)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(frame + field("RadioFrame.mode"), "BBBBH", 0x2b, 0, 0, offset & 1, 0)
            cpu.write(frame + field("RadioFrame.bit_offset"), "H", offset)
            cpu.write(link + field("RadioLink.last_bit_offset"), "h", before)
        pair.call("radio_role_page", link, 596, budget=50000)
        require(pair.factory.read(frame + field("RadioFrame.window"), "H") == (80,), "Page window")
        release()

    # Latching the train clock can span an exchange-frame reassignment.
    # The phase and page window still refer to the original frame.
    other = pair.call("radio_frame_alloc", result=True)
    require(other and other != frame, "Distinct exchange frames")
    for cpu in pair.both:
        cpu.write(frame + field("RadioFrame.window"), "H", 8)
        cpu.write(frame + field("RadioFrame.bit_offset"), "H", 0)
        cpu.write(other + field("RadioFrame.window"), "H", 16)
        cpu.write(other + field("RadioFrame.bit_offset"), "H", 100)
        cpu.write(link + field("RadioLink.last_bit_offset"), "h", 0)

        def switch(address, width, write, value, cpu=cpu):
            if address == CLOCK and not write:
                cpu.write(link + field("RadioLink.frame"), "I", other)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(switch)
    pair.call("radio_role_page", link, 596, budget=50000)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
    require(pair.factory.read(link + field("RadioLink.frame"), "I") == (other,),
            "Frame changed on the clock read")
    require(pair.factory.read(link + field("RadioLink.last_bit_offset"), "h") == (-12,),
            "Original signed offset")
    require(pair.factory.read(frame + field("RadioFrame.bit_offset"), "H") == (613,),
            "Correct the original phase")
    require(pair.factory.read(other + field("RadioFrame.bit_offset"), "H") == (100,),
            "Preserve the replacement phase")
    release()
    counts, coverage = pair.results()

    # Page and page scan first allocate a request, then a 12-byte
    # owner. Leave room for neither, or for the request alone. Both
    # failures reach the same assertion before the frame is published.
    pool, owner = at("acl_tx_pool"), size("RadioRoleSwitch")
    for name, request in (("radio_role_scan", size("PageScan")),
                          ("radio_role_page", size("Page"))):
        for remaining in (0, request):
            pair, link = connected(elf, app, DiscoveryPort)
            free = pair.call("lbuf_free_space", pool, result=True)
            # A split leaves a second 28-byte buffer header.
            reserve = free - (remaining + 28 if remaining else 0)
            require(reserve > 0 and pair.call("bt_malloc", reserve, result=True),
                    "Reserve the transmit pool")
            require(pair.call("lbuf_free_space", pool, result=True) == remaining,
                    "Free transmit capacity")
            frame = pair.read_pointer(link + field("RadioLink.frame"))
            before = pair.factory.load(frame, size("RadioFrame"))
            for cpu in pair.both:
                cpu.observe_call(cpu.symbols["bt_malloc"],
                                 lambda n, *_, m=cpu: m.events.append(n))
            halt(pair, name, link, 0)
            for cpu in pair.both:
                require(cpu.events == ([request, owner] if remaining else [request]),
                        "Role allocations")
                require(cpu.read(link + field("RadioLink.role_switch"), "I") == (0,) and
                        cpu.load(frame, size("RadioFrame")) == before,
                        "Failed role change modified the frame")
            extra, visited = pair.results()
            counts.update(extra)
            coverage.update(visited)

    # The reset procedure requires all ordinary ACL links to have been
    # released first. A role command likewise requires a matching peer.
    for resetting in (False, True):
        pair, link = connected(elf, app, DiscoveryPort)
        if resetting:
            halt(pair, "classic_reset")
        else:
            peer = pair.factory.load(link + field("RadioLink.address"), 6)
            for cpu in pair.both:
                cpu.store(DATA, bytes(value ^ 0xFF for value in peer) + bytes(1))
            halt(pair, "classic_link_policy", 0x080B, DATA)
        require(pair.factory.read(classic("handle"), "H") == (8,) and
                pair.factory.read(classic("link"), "I") == (link,), "Retain the active ACL link")
        extra, visited = pair.results()
        counts.update(extra)
        coverage.update(visited)
    return counts, coverage


def test_timing(elf, app):
    pair, link = connected(elf, app)
    pair.call("lmp_role_open", FIRST)
    change = pair.read_pointer(classic("role_switch"))
    pair.windows += ((change, size("RoleSwitch")),)
    require(pair.factory.load(change, size("RoleSwitch")) == bytes(12)+b"\xff\xff"+bytes(6),
            "Role change starts with two unassigned timers")
    pair.call("lmp_role_open", FIRST)
    require(pair.factory.read(classic("role_switch"), "I") == (change,),
            "Reuse the pending role change")
    timer = pair.call("slot_timer_allocate", result=True)
    for role, now, lead in product((0, 1), (20, 0x7fffff0), (-3, 0, 1, 2, 5, 6, 8, 9, 120)):
        instant = (now + lead) & 0x7ffffff
        for cpu in pair.both:
            cpu.write(classic("role"), "B", role)
            cpu.write(link + field("RadioLink.link_flags"), "B", role << 3)
            cpu.regs[CLOCK] = now
            cpu.write(change + field("RoleSwitch.instant"), "I", instant)
            cpu.write(change + field("RoleSwitch.timer"), "BB", timer, 255)
        pair.call("lmp_switch_schedule", FIRST, budget=40000)
        timeout, = pair.factory.read(change + field("RoleSwitch.timeout"), "B")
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
        require(pair.factory.read(change + field("RoleSwitch.timeout"), "B") == (255,),
                "Preparation timer released")
        if lead == 120:
            fire(pair, when & 0x7ffffff, 1 << timer)
            switch = pair.read_pointer(link + field("RadioLink.role_switch"))
            page = pair.read_pointer(switch + field("RadioRoleSwitch.page"))
            scan = pair.read_pointer(switch + field("RadioRoleSwitch.scan"))
            require(bool(page) == bool(role) and bool(scan) != bool(role), "New role procedure")
            require(pair.factory.read(change, "I") == (FIRST,), "Switch context saved")
            pair.call("bt_free", page or scan)
            pair.call("bt_free", switch)
            for cpu in pair.both:
                cpu.write(link + field("RadioLink.role_switch"), "I", 0)
            timer = pair.call("slot_timer_allocate", result=True)

    # Publish a different switch instant during the native clock sample.
    for cpu in pair.both:
        cpu.regs[CLOCK] = 100
        cpu.write(classic("role"), "B", 0)
        cpu.write(change + field("RoleSwitch.instant"), "I", 130)
        cpu.write(change + field("RoleSwitch.timer"), "BB", timer, 255)

        def replace(address, width, write, value, cpu=cpu):
            if address == CLOCK and not write and cpu.read(classic("role_switch"),
                                                           "I") == (cpu.at(change),):
                cpu.store(DATA, cpu.load(change, size("RoleSwitch")))
                cpu.write(DATA + field("RoleSwitch.instant"), "I", 180)
                cpu.write(classic("role_switch"), "I", DATA)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(replace)
    pair.call("lmp_switch_schedule", FIRST)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.regs[SLOTS+4+4*timer] == 178, "Updated instant before switch scheduling")
        cpu.write(classic("role_switch"), "I", change)
    pair.call("lmp_role_close", FIRST)
    require(pair.factory.read(classic("role_switch"), "I") == (0,),
            "Release role change after both timers")
    return pair.results()
