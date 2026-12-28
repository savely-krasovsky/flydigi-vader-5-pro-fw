"""Sniff timer ownership and radio activity over complete sleep/wake cycles."""

from itertools import product

from addresses import at, field, size
from board import controller
from machine import require
from test_diff_classic_clock import CLOCK, SLOTS, fire
from test_diff_discovery import DATA, event
from test_diff_lmp_release import connected
from test_diff_radio_link import open_link
from test_diff_sniff import FIRST, SECOND, classic, pop

ACTIVE = at("active_sniff_links")
MASK = (1 << 27)-1


def setup(elf, app):
    pair, link = connected(elf, app)
    pair.call("radio_sniff_init")
    sniff = pair.call("sniff_open", FIRST, result=True)
    pair.windows += ((sniff, size("SniffConnection")),)
    return pair, link, sniff


def test_sniff_schedule(elf, app):
    pair, _, sniff = setup(elf, app)
    timer, = pair.factory.read(sniff + field("SniffConnection.timer"), "B")
    for interval, phase, now, timing in product((1, 63, 64, 65, 128, 800, 0xfffe),
                                                 (0, 1, 32, 64), (0, 1, 255, MASK), (0, 2)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(sniff + field("SniffConnection.timing"), "B", timing)
            cpu.write(sniff + field("SniffConnection.offset"), "HH", phase % interval, interval)
        pair.call("sniff_schedule", FIRST)
        if interval < 64:
            require(pair.factory.read(sniff + field("SniffConnection.wake_instant"), "I") == (0,),
                    "Short interval ignored")
        else:
            deadline = pair.factory.regs[SLOTS+4+timer*4]
            require(pair.factory.read(sniff + field("SniffConnection.wake_instant"), "I") ==
                    (deadline & MASK,), "Wrapped wake clock")

    # Subsequent windows keep at least half an interval between the
    # current slot and preparation, including across the 27-bit wrap.
    for role, interval, now, timing in product((0, 1), (64, 66, 128),
                                                (0, 1, 2, 3, 31, 32, 33, MASK), (0, 2)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(classic("role"), "B", role)
            cpu.write(sniff + field("SniffConnection.timing"), "B", timing)
            cpu.write(sniff + field("SniffConnection.offset"), "HH", 2, interval)
        pair.call("schedule_next", FIRST, 0)
        clock = now ^ (timing << 25)
        delay = (-clock) % interval  # Offset and preparation both take two slots.
        if delay < interval // 2:
            delay += interval
        wake = at("sniff_wake") if role else at("sniff_prepare")
        require(pair.factory.read(at("baseband", f"timers[{timer}].handler"), "I") == (wake,),
                "Role-specific callback")
        require(pair.factory.read(sniff + field("SniffConnection.wake_offset"), "b") == (2,),
                "Preparation time")
        require(pair.factory.read(sniff + field("SniffConnection.wake_instant"), "I") ==
                ((now+delay) & MASK,), "Next sniff anchor")
        require(pair.factory.regs[SLOTS+4+4*timer] == now+delay, "Unwrapped hardware deadline")

    for cpu in pair.both:
        cpu.write(classic("esco", 1), "I", SECOND)
    for _ in range(2):
        pair.call("sniff_schedule", FIRST)
        require(pair.factory.read(sniff + field("SniffConnection.timer"), "B") == (255,),
                "No timer with eSCO")
    return pair.results()


def tick(pair, sniff, expected):
    timer, = pair.factory.read(sniff + field("SniffConnection.timer"), "B")
    require(pair.factory.read(at("baseband", f"timers[{timer}].handler"), "I") == (expected,),
            "Installed sniff callback")
    next_clock = pair.factory.regs[SLOTS+4+4*timer] & MASK
    fire(pair, next_clock, 1 << timer)


def accept(pair, connection, sniff, role, phase):
    for cpu in pair.both:
        cpu.write(connection + field("LmpConnection.role"), "B", role)
        cpu.write(sniff + field("SniffConnection.negotiations"), "B", 5)
        cpu.write(sniff + field("SniffConnection.offset"), "HHHH", phase, 128, 3, 1)
    pair.call("sniff_accepted", connection)
    handle, = pair.factory.read(connection + field("LmpConnection.handle"), "H")
    require(event(pair) == bytes([20, 6, 0, handle, 0, 2, 128, 0]), "Sniff mode event")
    tick(pair, sniff, at("sniff_begin"))


def test_cycle(elf, app):
    pair, link, sniff = setup(elf, app)
    for role in (0, 1):
        for cpu in pair.both:
            cpu.regs[CLOCK] = 0
            cpu.write(link + field("RadioLink.link_flags"), "B", role << 3)
        accept(pair, FIRST, sniff, role, 96)
        require(pair.factory.read(ACTIVE, "B") == (1,), "One link sleeping")
        for cycle in range(3):
            tick(pair, sniff, at("sniff_sleep"))
            if not role:
                tick(pair, sniff, at("sniff_prepare"))
            if cycle == 2:
                pair.call("sniff_exit", FIRST)
            tick(pair, sniff, at("sniff_wake"))
            tick(pair, sniff, at("sniff_listen"))
        require(pop(pair, link) == bytes([48 | role]), "Exit at next listen window")
        pair.call("sniff_stopped", FIRST)
        require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Active mode event")
        require(pair.factory.read(ACTIVE, "B") == (0,), "Awake")
        sniff = pair.call("sniff_open", FIRST, result=True)
    for sent in (False, True):
        accept(pair, FIRST, sniff, 0, 96)
        for cpu in pair.both:
            if sent:
                flags, = cpu.read(link + field("RadioLink.mode_flags"), "B")
                cpu.write(link + field("RadioLink.mode_flags"), "B", flags | 4)
                cpu.write(sniff, "B", 9)
            else:
                cpu.write(classic("mode"), "B", 0)
        tick(pair, sniff, at("sniff_sleep"))
        require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Exit on window close")
        require(pair.factory.read(ACTIVE, "B") == (0,), "Sniff owner released")
        sniff = pair.call("sniff_open", FIRST, result=True)
        require(not pair.factory.read(link + field("RadioLink.mode_flags"), "B")[0] & 4,
                "New window clears unsniff")
    pair.call("sniff_stopped", FIRST)
    pair.call("sniff_stopped", FIRST)
    pair.call("sniff_accepted", FIRST)
    return pair.results()


def pair_cycle(elf, app, reassign, *, extending=False):
    pair, _, sniff = setup(elf, app)
    other = open_link(pair, 1, 1)
    for cpu in pair.both:
        cpu.write(classic("handle", 1), "H", 9)
        cpu.write(classic("link", 1), "I", other)
        cpu.regs[CLOCK] = 0
    second = pair.call("sniff_open", SECOND, result=True)
    pair.windows += ((second, size("SniffConnection")),)
    accept(pair, FIRST, sniff, 0, 100)
    accept(pair, SECOND, second, 1, 110)
    require(pair.factory.read(ACTIVE, "B") == (2,), "Two sleeping links")
    if not reassign:
        tick(pair, sniff, at("sniff_sleep"))
        if not extending:
            tick(pair, second, at("sniff_sleep"))
            return pair.results()
        # The first link is extending its listen window. The second
        # must use the unadjusted lead and leave the idle deadline alone.
        idle, = pair.factory.read(controller("radio_idle_until"), "I")
        for cpu in pair.both:
            cpu.write(sniff, "B", 0x11)
        tick(pair, second, at("sniff_sleep"))
        require(pair.factory.read(second + field("SniffConnection.wake_offset"), "b") == (2,),
                "Two slots before the anchor")
        require(pair.factory.read(controller("radio_idle_until"), "I") == (idle,),
                "Idle deadline unchanged")
        return pair.results()

    # Replace the second link's window while the first deadline is armed.
    timer, = pair.factory.read(sniff + field("SniffConnection.timer"), "B")
    for cpu in pair.both:
        cpu.store(DATA, cpu.load(second, size("SniffConnection")))
        cpu.write(DATA + field("SniffConnection.wake_instant"), "I", 50)

        def replace(address, width, write, value, cpu=cpu):
            if write and address == SLOTS+4+4*timer:
                cpu.write(classic("sniff", 1), "I", DATA)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(replace)
    tick(pair, sniff, at("sniff_sleep"))
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(controller("radio_idle_until"), "I") == (38,),
                "Idle margin before new second window")
        cpu.write(classic("sniff", 1), "I", second)
    tick(pair, second, at("sniff_sleep"))
    return pair.results()


def test_pair(elf, app):
    calls, coverage = pair_cycle(elf, app, False)
    extra, changed = pair_cycle(elf, app, True)
    transition, active = pair_cycle(elf, app, False, extending=True)
    return calls + extra + transition, coverage | changed | active


def test_wrap(elf, app):
    pair, link, sniff = setup(elf, app)
    accept(pair, FIRST, sniff, 0, 100)
    timer, = pair.factory.read(sniff + field("SniffConnection.timer"), "B")
    require(pair.factory.read(sniff + field("SniffConnection.wake_offset"), "b") == (0,),
            "No initial wake lead")
    for cpu in pair.both:
        cpu.regs[CLOCK] = 100
    pair.call("sniff_wake", FIRST)
    require(pair.factory.read(at("baseband", f"timers[{timer}].handler"), "I") ==
            (at("sniff_sleep"),), "Already listening")
    require(pair.factory.regs[SLOTS+4+4*timer] == 106, "Sleep after three attempts")
    # An extension belongs to the current listen window. The next timer
    # uses the updated attempt count even when the extension was cleared.
    for cpu in pair.both:
        cpu.regs[CLOCK] = 512
        cpu.write(sniff, "B", 0x11)

        def update(address, width, write, value, cpu=cpu):
            if address == CLOCK and not write:
                cpu.write(sniff, "B", 1)
                cpu.write(sniff + field("SniffConnection.attempts"), "H", 5)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(update)
    pair.call("sniff_listen", FIRST)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.regs[SLOTS+4+4*timer] == 512+2*5+4, "Listen deadline with extension")
    for now in (0x7ffed3f, 0x7ffed40, 0x7ffed41, MASK):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(sniff, "B", 1)
        pair.call("sniff_listen", FIRST)
        expected = b"\x30" if now >= 0x7ffed41 else None
        require(pop(pair, link) == expected, "Exit before clock wrap")
    return pair.results()


def test_peer(elf, app):
    pair, link = connected(elf, app)
    pair.call("radio_sniff_init")
    for role, active in product((0, 1), (False, True)):
        for cpu in pair.both:
            cpu.write(FIRST, "B", role ^ 1)
            cpu.write(classic("role"), "B", role)
            cpu.write(DATA, "BHHHH", 2, 7, 128, 2, 1)
        pair.call("sniff_peer_request", FIRST, DATA)
        require(pop(pair, link) == bytes([7-role, 23]), "Accepted sniff")
        require(event(pair) == bytes.fromhex("14 06 00 0800 02 8000"), "Sniff accepted")
        pair.call("sniff_peer_request", FIRST, DATA)
        require(not pop(pair, link), "Duplicate request")
        for cpu in pair.both:
            cpu.write(FIRST, "B", role)
        pair.call("sniff_peer_request", FIRST, DATA)
        require(pop(pair, link) == bytes([8+role, 23, 12]), "Conflicting transaction")
        if active:
            sniff, = pair.factory.read(classic("sniff"), "I")
            tick(pair, sniff, at("sniff_begin"))
            require(pair.factory.read(ACTIVE, "B") == (1,), "Active before peer exit")
        pair.call("sniff_peer_exit", FIRST)
        require(pop(pair, link) == bytes([6+role, 24]), "Unsniff response")
        if not role:
            pair.call("sniff_stopped", FIRST)
        require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Unsniff complete")
        require(pair.factory.read(ACTIVE, "B") == (0,), "Peer exit releases the window")
        pair.call("sniff_peer_exit", FIRST)
    return pair.results()


def test_counterproposal(elf, app):
    pair, _, first = setup(elf, app)
    other = open_link(pair, 1, 1)
    for cpu in pair.both:
        cpu.write(classic("handle", 1), "H", 9)
        cpu.write(classic("link", 1), "I", other)
        cpu.write(classic("role", 1), "B", 1)
    second = pair.call("sniff_open", SECOND, result=True)
    proposals = (
        (0, 0, 128, 3, 1, "2e 00 4000 8000 0300 0100"),
        (0, 126, 128, 3, 1, "2e 00 3e00 8000 0300 0100"),
        (2, 776, 800, 0x123, 0x134, "2e 02 2800 2003 2301 3401"),
        (0, 0, 128, 3, 1, "08 17 11"),
    )
    for timing, offset, interval, attempts, timeout, reply in proposals:
        for cpu in pair.both:
            cpu.write(first + field("SniffConnection.offset"), "HH", 0, interval)
            cpu.write(second + field("SniffConnection.timing"), "BxHH", 0, 0, interval)
            cpu.write(DATA, "BHHHH", timing, offset, interval, attempts, timeout)
        pair.call("sniff_peer_request", SECOND, DATA)
        require(pop(pair, other) == bytes.fromhex(reply), "Counterproposal fields and limit")
    require(pair.factory.read(classic("sniff", 1), "I") == (0,), "Sniff resource released")
    return pair.results()
