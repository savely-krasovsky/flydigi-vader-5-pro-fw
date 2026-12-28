"""Time sharing between LE slots and the Classic radio."""

import itertools

from baseband import FRAME, LINK
from diff_kernel import KernelPair
from diff_le import EXCHANGE, RADIOS, slot_pair
from machine import require

TURN, PAGE, INQUIRY, LINKS = 0x4EB0, 0x4F5C, 0x4F64, 0x11328
CLASSIC_WINDOWS = ((PAGE, 12), (LINKS, 8), (LINK, 1024))


def classic_links(pair):
    for device in pair.both:
        device.write(LINKS, "2I", LINKS, LINKS)
    for link in (LINK, LINK+320):
        pair.call("list_add_tail", 0x1E0E274, link, LINKS)


def compare_sniff(elf, app):
    pair = KernelPair(elf, app, CLASSIC_WINDOWS)
    classic_links(pair)
    for page, inquiry, frames, flags in itertools.product(range(2), range(2), range(4), range(4)):
        for device in pair.both:
            device.write(PAGE, "I", page)
            device.write(INQUIRY, "I", inquiry)
            for index in range(2):
                link = LINK + 320*index
                device.write(link+228, "I", FRAME if frames & (1 << index) else 0)
                device.write(link+43, "B", 0xFF if flags & (1 << index) else 0xFD)
        sleeping = pair.call("radio_all_sleeping", 0x1E1693C, result=True)
        require(sleeping == int(not page and not inquiry and frames != 0 and
                                flags & frames == frames), "BR/EDR sniff eligibility")
    return pair.results()


def compare(elf, app):
    pair = slot_pair(elf, app)
    pair.windows += ((TURN, 1),)
    for count in (1, 2):
        pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
        require(pair.factory.read(EXCHANGE+0x2140, "B") == (count,), "Active LE slot count")
        require(pair.factory.read(EXCHANGE+4, "6H") == (0,) * 6, "Unused LE instance flags")
        pair.call("le_arbitrate", 0x1E187B8)
    for device in pair.both:
        device.write(TURN, "B", 0)
        device.write(RADIOS+338, "BB", 1, 0)
        device.write(RADIOS+596+338, "BB", 3, 0)
    for state in (1, 3, 1, 3):
        pair.call("le_arbitrate", 0x1E187B8)
        require(pair.factory.read(TURN, "B") == (state,), "Alternate scanning and initiating")
        for index, role in enumerate((1, 3)):
            expected = 2 if state == role else 1
            require(pair.factory.read(RADIOS+596*index+339, "B") == (expected,),
                    "Resume only the selected LE role")
    for a, b in itertools.product((0, 1, 2, 3, 6, 7), repeat=2):
        for clock, pending in ((0, 0), (3, 0), (13, 0), (14, 0), (100, 1), (65536, 0)):
            for device in pair.both:
                device.write(RADIOS+338, "B", a)
                device.write(RADIOS+596+338, "B", b)
                device.regs[12] = 3
                device.regs[20] = pending
                for slot in range(2):
                    device.anchors[slot, 0] = clock & 0xffff
                    device.anchors[slot, 14] = 0x8000 | clock >> 16
            pair.call("le_arbitrate", 0x1E187B8, budget=12000)
    return pair.results()


EVENT_IRQ = 39
EXTRA = 0x4EB4


def enable_irq(pair):
    pair.windows += (*CLASSIC_WINDOWS, (TURN, 8))
    classic_links(pair)
    for device in pair.both:
        device.regs.update({12: 1, 20: 1, 48: 1, 52: 1})
        for i in (0, 1):
            for address in range(17):
                device.anchors[i, address] = 0


def event(pair):
    for device in pair.both:
        device.interrupt(EVENT_IRQ, budget=30000)
    pair.check("LE end of event")


def check_slot_rebind(pair):
    """The radio can change during a link's end-of-event callback."""
    from diff_le import SLOTS
    from diff_le_link import new_link

    link = new_link(pair)
    replacement = pair.call("le_radio_alloc", 0x1E1A108, result=True)
    require(replacement == RADIOS+596, "Spare LE radio")
    enable_irq(pair)
    action = 0x1DF8400
    for cpu in pair.both:
        def rebind(owner, *_, machine=cpu):
            require(owner == link, "LE end-of-event owner")
            machine.write(SLOTS, "I", replacement)
            machine.write(EXCHANGE, "H", 0x8000 | (replacement-EXCHANGE))

        cpu.hook(action, rebind)
        cpu.write(RADIOS+88, "H", 7)
        cpu.write(RADIOS+591, "B", 17)
        cpu.write(replacement+338, "B", 2)
        cpu.write(replacement+591, "B", 19)
    pair.call("le_at_event", 0x1E1AC4C, link, action, 7)
    event(pair)
    require(pair.factory.read(SLOTS, "I") == (replacement,), "LE callback did not rebind slot")
    require(pair.factory.read(RADIOS+591, "B") == (17,), "Priority applied to old radio")
    require(pair.factory.read(replacement+591, "B") == (26,), "Advertising priority after rebind")


def compare_events(elf, app):
    from diff_le import POWER, SLOTS, RadioExchange
    from diff_le_link import link_pair, new_link, start_advertising

    advertising = link_pair(elf, app, RadioExchange)
    start_advertising(advertising, 0)
    enable_irq(advertising)
    for bank, enabled, pending, wake in itertools.product(range(2), (0, 1), (0, 1), (0, 128)):
        for device in advertising.both:
            device.write(RADIOS+14, "H", bank)
            device.write(POWER+46, "B", 1)
            device.regs.update({12: enabled, 20: pending, 28: wake, 48: 3, 52: 2})
        event(advertising)

    pair = link_pair(elf, app, RadioExchange)
    new_link(pair)
    enable_irq(pair)
    for device in pair.both:
        device.write(SLOTS+20, "I", POWER)
        device.write(POWER+46, "B", 1)
        device.write(RADIOS+502, "BB", 255, 7)
        device.write(RADIOS+328, "II", 60, 280)
    for i, (priority, received, state) in enumerate(itertools.product(
            (0, 19, 20, 25, 26, 28, 30, 31, 62, 0xff), (0, 1, 2, 3, 6, 8, 254), (6, 7))):
        for device in pair.both:
            device.write(RADIOS+591, "B", priority)
            device.write(RADIOS+338, "B", state)
            device.write(RADIOS+326, "B", received)
            device.write(RADIOS+349, "BH", 1, (i + (0, 1, 2, 65535)[i % 4]) & 65535)
            device.write(RADIOS+88, "H", i)
            device.write(LINK+228, "I", FRAME if i % 5 == 1 else 0)
            device.write(LINK+43, "B", 2)
            device.anchors[0, 0] = 10
            device.regs[28] = 0x80 if i & 1 else 0
        event(pair)
        require(pair.factory.read(POWER+44, "B") == (1 - i % 2,), "Radio power request")
    for latency, hold, received, queued in itertools.product(
            (0, 1), (0, 1, 2), (0, 1), (0, 384, 388, 400, 408)):
        for device in pair.both:
            device.write(RADIOS+342, "BB", 1, latency)
            device.write(RADIOS+346, "H", hold)
            device.write(RADIOS+326, "B", received)
            for offset in (384, 388, 400, 408):
                empty = RADIOS + offset if offset >= 400 else 0
                device.write(RADIOS+offset, "I", LINK if offset == queued else empty)
            device.anchors[0, 2] = 0xA55A
            device.anchors[0, 9] = 0x5AA5
        event(pair)
    for offset, clock, phase in itertools.product(
            (-2048, -626, -526, -525, -1, 0, 1, 100, 725, 2047), (0, 1, 10), (0, 10, 625, 626)):
        for device in pair.both:
            device.write(RADIOS+326, "B", 0)
            device.write(EXTRA, "I", 100)
            device.anchors[0, 0] = clock
            device.anchors[0, 7] = offset & 0xfff
            device.regs[-16] = phase
        event(pair)
    # Step across each signed 625 us phase boundary. An advance that
    # would consume the last clock slot must leave the frame untouched.
    for phase, carry, offset in ((-526, 1, -1), (-525, 0, -625), (-1, 0, -101),
                                 (0, 1, -100), (99, 1, -1), (100, 0, 0),
                                 (624, 0, 524), (625, 1, 525), (724, 1, 624), (725, 0, 625)):
        for clock in (carry, carry+1):
            for device in pair.both:
                device.write(RADIOS+325, "BB", 1, 0)
                device.write(RADIOS+338, "B", 7)
                device.write(RADIOS+342, "B", 0)
                device.write(RADIOS+34, "HH", 280, 0)
                device.write(EXTRA, "I", 0)
                device.anchors[0, 0] = clock
                device.anchors[0, 14] = 0
                device.anchors[0, 16] = 0xFFFF
                device.anchors[0, 7] = phase & 0xFFF
                device.regs[-16] = 625
                device.regs[-8] = 0
            event(pair)
            advanced = clock > carry
            require(pair.factory.anchors[0, 16] == (carry if advanced else 0xFFFF),
                    "Whole-slot window carry")
            expected = (offset | 0x8000) & 0xFFFFFFFF if advanced else phase & 0xFFF
            require(pair.factory.anchors[0, 7] == expected, "Fractional window advance")
            require(pair.factory.read(RADIOS+34, "I") == (480 if advanced else 280,),
                    "Program both sides of the receive window")
    for i in range(25):
        for device in pair.both:
            device.write(RADIOS+326, "B", int(i == 24))
            device.regs[-16] = 50
            device.regs[-8] = 30
            device.anchors[0, 7] = 0
        event(pair)
    require(pair.factory.read(EXTRA, "I") == (0,) and
            pair.factory.read(RADIOS+34, "HH") == (280, 0), "Restore the nominal window")
    pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
    for mask, extended, state in itertools.product((2, 3), (0, 1), (1, 3, 6, 7)):
        for device in pair.both:
            device.write(RADIOS+596+338, "B", state)
            device.write(RADIOS+596+502, "B", 2)
            device.write(SLOTS+28+4, "I", LINK if extended else 0)
            device.write(SLOTS+28+20, "I", POWER)
            device.regs.update({12: 3, 20: mask, 28: 0x80, 48: 3, 52: mask})
        event(pair)
        # Extended events still participate in arbitration, but skip the
        # legacy radio's end-of-event bookkeeping.
        require(pair.factory.read(RADIOS+596+502, "B") == (2 if extended else 1,),
                "Extended event ownership")
    rebound = link_pair(elf, app, RadioExchange)
    check_slot_rebind(rebound)
    counts, coverage = pair.results()
    for scenario in (advertising, rebound):
        extra, visited = scenario.results()
        counts += extra
        coverage.update(visited)
    return counts, coverage


def compare_deadline(elf, app):
    pair = slot_pair(elf, app)

    def deadline():
        return pair.call("le_next_slot", 0x1E1A5EC, result=True)

    def available():
        return pair.call("radio_next_slot", 0x1E16A62, result=True)

    require(deadline() == 0xFFFFFFFF and available() == 0xFFFFFFFF, "No active slot")
    for _ in range(2):
        pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)

    # The Classic scheduler tests this word against zero, but the RF
    # adapter also preserves non-Boolean lead times and the hold sentinel.
    for priority, expected in ((0, 0x10000), (32, 0x55AA), (64, 0)):
        for device in pair.both:
            device.write(RADIOS+591, "B", priority)
            device.write(RADIOS+596+591, "B", 0)
            device.anchors[0, 0] = device.anchors[1, 0] = 4
            device.anchors[0, 14] = 0x8001
            device.anchors[1, 14] = 0x8002
            device.busy = 0
        require(available() == expected, "Classic view of the LE reservation")

    for first, second, clock, busy in itertools.product(
            (0, 19, 30, 31, 32, 62, 64, 128), (0, 30, 63), (0, 1, 4, 5, 7, 17, 18, 256), (0, 1)):
        for device in pair.both:
            device.write(RADIOS+591, "B", first)
            device.write(RADIOS+596+591, "B", second)
            device.anchors[0, 0] = clock
            device.anchors[1, 0] = 20
            device.anchors[0, 14] = device.anchors[1, 14] = 0x8000
            device.busy = busy
        deadline()
    for device in pair.both:
        device.busy = 0
        for radio in (RADIOS, RADIOS+596):
            device.write(radio+591, "B", 19)
        device.reads[8] = [0, 0, 15, 0]
        device.anchors[0, 0] = 13
    require(deadline() == 9, "Clock reload during the first sample")

    # The highest priority belongs to the later slot. The reservation
    # still goes to the first deadline, including both lead-time bounds.
    for lead in (2, 3, 13, 14):
        for device in pair.both:
            device.write(RADIOS+591, "B", 19 | 32)
            device.write(RADIOS+596+591, "B", 30)
            device.anchors[0, 0] = lead + 4
            device.anchors[1, 0] = 100
        reserved = 3 <= lead <= 13
        require(deadline() == (0 if reserved else 0x55AA), "Held LE deadline")
        require(pair.factory.read(RADIOS+591, "B") == (19 | 32 | (64 if reserved else 0),),
                "Reserve the earliest slot without changing its priority")
        require(pair.factory.read(RADIOS+596+591, "B") == (30,), "Later slot priority")
    # A busy anchor on the final status read vetoes a held reservation.
    for device in pair.both:
        device.anchors[0, 0] = 7
        device.reads[28] = [0, 2]
    require(deadline() == 0x55AA, "Hold retained after a late busy indication")
    require(pair.factory.read(RADIOS+591, "B") == (19 | 32,), "No reservation on a busy anchor")
    return pair.results()


if __name__ == "__main__":
    import sys
    from machine import reference

    calls, _ = compare_deadline(sys.argv[1], reference(sys.argv[2]))
    print(f"LE deadlines and Classic reservations matched {sum(calls.values())} calls")
