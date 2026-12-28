"""Sniff timer ownership and radio activity over complete sleep/wake cycles."""

from itertools import product

from board import CONTROLLER
from diff_classic_clock import CLOCK, SLOTS, STATE, fire
from diff_discovery import DATA, event
from diff_lmp_release import connected
from diff_radio_link import open_link
from diff_sniff import FIRST, SECOND, pop
from machine import require

ACTIVE = 0x4EB8
MASK = (1 << 27)-1


def setup(elf, app):
    pair, link = connected(elf, app)
    pair.call("radio_sniff_init", 0x1E21DCC)
    sniff = pair.call("sniff_open", 0x1E2741A, FIRST, result=True)
    pair.windows += ((sniff, 32),)
    return pair, link, sniff


def compare(elf, app):
    pair, _, sniff = setup(elf, app)
    timer, = pair.factory.read(sniff+3, "B")
    for interval, phase, now, timing in product((1, 63, 64, 65, 128, 800, 0xfffe),
                                                 (0, 1, 32, 64), (0, 1, 255, MASK), (0, 2)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(sniff+4, "B", timing)
            cpu.write(sniff+6, "HH", phase % interval, interval)
        pair.call("sniff_schedule", 0x1E272A4, FIRST)
        if interval < 64:
            require(pair.factory.read(sniff+28, "I") == (0,), "Short interval ignored")
        else:
            deadline = pair.factory.regs[SLOTS+4+timer*4]
            require(pair.factory.read(sniff+28, "I") == (deadline & MASK,), "Wrapped wake clock")

    # Subsequent windows keep at least half an interval between the
    # current slot and preparation, including across the 27-bit wrap.
    for role, interval, now, timing in product((0, 1), (64, 66, 128),
                                                (0, 1, 2, 3, 31, 32, 33, MASK), (0, 2)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(FIRST+42, "B", role)
            cpu.write(sniff+4, "B", timing)
            cpu.write(sniff+6, "HH", 2, interval)
        pair.call("schedule_next", 0x1E26F16, FIRST, 0)
        clock = now ^ (timing << 25)
        delay = (-clock) % interval  # Offset and preparation both take two slots.
        if delay < interval // 2:
            delay += interval
        wake = 0x1E27190 if role else 0x1E270E6
        require(pair.factory.read(STATE+20+8*timer, "I") == (wake,), "Role-specific callback")
        require(pair.factory.read(sniff+2, "b") == (2,), "Preparation time")
        require(pair.factory.read(sniff+28, "I") == ((now+delay) & MASK,), "Next sniff anchor")
        require(pair.factory.regs[SLOTS+4+4*timer] == now+delay, "Unwrapped hardware deadline")

    for cpu in pair.both:
        cpu.write(SECOND+124, "I", SECOND)
    for _ in range(2):
        pair.call("sniff_schedule", 0x1E272A4, FIRST)
        require(pair.factory.read(sniff+3, "B") == (255,), "No timer with eSCO")
    return pair.results()


def tick(pair, sniff, expected):
    timer, = pair.factory.read(sniff+3, "B")
    require(pair.factory.read(STATE+20+8*timer, "I") == (expected,), "Installed sniff callback")
    next_clock = pair.factory.regs[SLOTS+4+4*timer] & MASK
    fire(pair, next_clock, 1 << timer)


def accept(pair, connection, sniff, role, phase):
    for cpu in pair.both:
        cpu.write(connection+42, "B", role)
        cpu.write(sniff+1, "B", 5)
        cpu.write(sniff+6, "HHHH", phase, 128, 3, 1)
    pair.call("sniff_accepted", 0x1E2732A, connection)
    handle, = pair.factory.read(connection+88, "H")
    require(event(pair) == bytes([20, 6, 0, handle, 0, 2, 128, 0]), "Sniff mode event")
    tick(pair, sniff, 0x1E26E00)


def compare_cycle(elf, app):
    pair, link, sniff = setup(elf, app)
    for role in (0, 1):
        for cpu in pair.both:
            cpu.regs[CLOCK] = 0
            cpu.write(link+39, "B", role << 3)
        accept(pair, FIRST, sniff, role, 96)
        require(pair.factory.read(ACTIVE, "B") == (1,), "One link sleeping")
        for cycle in range(3):
            tick(pair, sniff, 0x1E26FFE)
            if not role:
                tick(pair, sniff, 0x1E270E6)
            if cycle == 2:
                pair.call("sniff_exit", 0x1E26FE2, FIRST)
            tick(pair, sniff, 0x1E27190)
            tick(pair, sniff, 0x1E2710A)
        require(pop(pair, link) == bytes([48 | role]), "Exit at next listen window")
        pair.call("sniff_stopped", 0x1E27354, FIRST)
        require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Active mode event")
        require(pair.factory.read(ACTIVE, "B") == (0,), "Awake")
        sniff = pair.call("sniff_open", 0x1E2741A, FIRST, result=True)
    for sent in (False, True):
        accept(pair, FIRST, sniff, 0, 96)
        for cpu in pair.both:
            if sent:
                flags, = cpu.read(link+43, "B")
                cpu.write(link+43, "B", flags | 4)
                cpu.write(sniff, "B", 9)
            else:
                cpu.write(FIRST+75, "B", 0)
        tick(pair, sniff, 0x1E26FFE)
        require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Exit on window close")
        require(pair.factory.read(ACTIVE, "B") == (0,), "Sniff owner released")
        sniff = pair.call("sniff_open", 0x1E2741A, FIRST, result=True)
        require(not pair.factory.read(link+43, "B")[0] & 4, "New window clears unsniff")
    pair.call("sniff_stopped", 0x1E27354, FIRST)
    pair.call("sniff_stopped", 0x1E27354, FIRST)
    pair.call("sniff_accepted", 0x1E2732A, FIRST)
    return pair.results()


def pair_cycle(elf, app, reassign, *, extending=False):
    pair, _, sniff = setup(elf, app)
    other = open_link(pair, 1, 1)
    for cpu in pair.both:
        cpu.write(SECOND+88, "H", 9)
        cpu.write(SECOND+116, "I", other)
        cpu.regs[CLOCK] = 0
    second = pair.call("sniff_open", 0x1E2741A, SECOND, result=True)
    pair.windows += ((second, 32),)
    accept(pair, FIRST, sniff, 0, 100)
    accept(pair, SECOND, second, 1, 110)
    require(pair.factory.read(ACTIVE, "B") == (2,), "Two sleeping links")
    if not reassign:
        tick(pair, sniff, 0x1E26FFE)
        if not extending:
            tick(pair, second, 0x1E26FFE)
            return pair.results()
        # The first link is extending its listen window. The second
        # must use the unadjusted lead and leave the idle deadline alone.
        idle, = pair.factory.read(CONTROLLER+416, "I")
        for cpu in pair.both:
            cpu.write(sniff, "B", 0x11)
        tick(pair, second, 0x1E26FFE)
        require(pair.factory.read(second+2, "b") == (2,), "Two slots before the anchor")
        require(pair.factory.read(CONTROLLER+416, "I") == (idle,), "Idle deadline unchanged")
        return pair.results()

    # Replace the second link's window while the first deadline is armed.
    timer, = pair.factory.read(sniff+3, "B")
    for cpu in pair.both:
        cpu.store(DATA, cpu.load(second, 32))
        cpu.write(DATA+28, "I", 50)

        def replace(address, width, write, value, cpu=cpu):
            if write and address == SLOTS+4+4*timer:
                cpu.write(SECOND+120, "I", DATA)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(replace)
    tick(pair, sniff, 0x1E26FFE)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.read(CONTROLLER+416, "I") == (38,), "Idle margin before new second window")
        cpu.write(SECOND+120, "I", second)
    tick(pair, second, 0x1E26FFE)
    return pair.results()


def compare_pair(elf, app):
    calls, coverage = pair_cycle(elf, app, False)
    extra, changed = pair_cycle(elf, app, True)
    transition, active = pair_cycle(elf, app, False, extending=True)
    return calls + extra + transition, coverage | changed | active


def compare_wrap(elf, app):
    pair, link, sniff = setup(elf, app)
    accept(pair, FIRST, sniff, 0, 100)
    timer, = pair.factory.read(sniff+3, "B")
    require(pair.factory.read(sniff+2, "b") == (0,), "No initial wake lead")
    for cpu in pair.both:
        cpu.regs[CLOCK] = 100
    pair.call("sniff_wake", 0x1E27190, FIRST)
    require(pair.factory.read(STATE+20+8*timer, "I") == (0x1E26FFE,), "Already listening")
    require(pair.factory.regs[SLOTS+4+4*timer] == 106, "Sleep after three attempts")
    # An extension belongs to the current listen window. The next timer
    # uses the updated attempt count even when the extension was cleared.
    for cpu in pair.both:
        cpu.regs[CLOCK] = 512
        cpu.write(sniff, "B", 0x11)

        def update(address, width, write, value, cpu=cpu):
            if address == CLOCK and not write:
                cpu.write(sniff, "B", 1)
                cpu.write(sniff+10, "H", 5)
            return cpu.mmio(address, width, write, value)

        cpu.cpu.set_mmio(update)
    pair.call("sniff_listen", 0x1E2710A, FIRST)
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        require(cpu.regs[SLOTS+4+4*timer] == 512+2*5+4, "Listen deadline with extension")
    for now in (0x7ffed3f, 0x7ffed40, 0x7ffed41, MASK):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
            cpu.write(sniff, "B", 1)
        pair.call("sniff_listen", 0x1E2710A, FIRST)
        expected = b"\x30" if now >= 0x7ffed41 else None
        require(pop(pair, link) == expected, "Exit before clock wrap")
    return pair.results()


def compare_peer(elf, app):
    pair, link = connected(elf, app)
    pair.call("radio_sniff_init", 0x1E21DCC)
    for role, active in product((0, 1), (False, True)):
        for cpu in pair.both:
            cpu.write(FIRST, "B", role ^ 1)
            cpu.write(FIRST+42, "B", role)
            cpu.write(DATA, "BHHHH", 2, 7, 128, 2, 1)
        pair.call("sniff_peer_request", 0x1E2750C, FIRST, DATA)
        require(pop(pair, link) == bytes([7-role, 23]), "Accepted sniff")
        require(event(pair) == bytes.fromhex("14 06 00 0800 02 8000"), "Sniff accepted")
        pair.call("sniff_peer_request", 0x1E2750C, FIRST, DATA)
        require(not pop(pair, link), "Duplicate request")
        for cpu in pair.both:
            cpu.write(FIRST, "B", role)
        pair.call("sniff_peer_request", 0x1E2750C, FIRST, DATA)
        require(pop(pair, link) == bytes([8+role, 23, 12]), "Conflicting transaction")
        if active:
            sniff, = pair.factory.read(FIRST+120, "I")
            tick(pair, sniff, 0x1E26E00)
            require(pair.factory.read(ACTIVE, "B") == (1,), "Active before peer exit")
        pair.call("sniff_peer_exit", 0x1E27634, FIRST)
        require(pop(pair, link) == bytes([6+role, 24]), "Unsniff response")
        if not role:
            pair.call("sniff_stopped", 0x1E27354, FIRST)
        require(event(pair) == bytes.fromhex("14 06 00 0800 00 0000"), "Unsniff complete")
        require(pair.factory.read(ACTIVE, "B") == (0,), "Peer exit releases the window")
        pair.call("sniff_peer_exit", 0x1E27634, FIRST)
    return pair.results()


def compare_counterproposal(elf, app):
    pair, _, first = setup(elf, app)
    other = open_link(pair, 1, 1)
    for cpu in pair.both:
        cpu.write(SECOND+88, "H", 9)
        cpu.write(SECOND+116, "I", other)
        cpu.write(SECOND+42, "B", 1)
    second = pair.call("sniff_open", 0x1E2741A, SECOND, result=True)
    proposals = (
        (0, 0, 128, 3, 1, "2e 00 4000 8000 0300 0100"),
        (0, 126, 128, 3, 1, "2e 00 3e00 8000 0300 0100"),
        (2, 776, 800, 0x123, 0x134, "2e 02 2800 2003 2301 3401"),
        (0, 0, 128, 3, 1, "08 17 11"),
    )
    for timing, offset, interval, attempts, timeout, reply in proposals:
        for cpu in pair.both:
            cpu.write(first+6, "HH", 0, interval)
            cpu.write(second+4, "BxHH", 0, 0, interval)
            cpu.write(DATA, "BHHHH", timing, offset, interval, attempts, timeout)
        pair.call("sniff_peer_request", 0x1E2750C, SECOND, DATA)
        require(pop(pair, other) == bytes.fromhex(reply), "Counterproposal fields and limit")
    require(pair.factory.read(SECOND+120, "I") == (0,), "Sniff resource released")
    return pair.results()
