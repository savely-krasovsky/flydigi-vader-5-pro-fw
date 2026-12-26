"""Time sharing between LE slots and the Classic radio."""

import itertools

from baseband import FRAME, LINK
from diff_kernel import KernelPair
from diff_le import RADIOS, slot_pair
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
    for _ in range(2):
        pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
        pair.call("le_arbitrate", 0x1E187B8)
    for a, b in itertools.product((0, 1, 2, 3, 6, 7), repeat=2):
        for clock, pending in ((0, 0), (3, 0), (13, 0), (14, 0), (100, 1), (65536, 0)):
            for device in pair.both:
                device.write(RADIOS+338, "B", a)
                device.write(RADIOS+596+338, "B", b)
                device.regs[12] = 3
                device.regs[16] = pending
                for slot in range(2):
                    device.anchors[slot, 0] = clock & 0xffff
                    device.anchors[slot, 14] = 0x8000 | clock >> 16
            pair.call("le_arbitrate", 0x1E187B8, budget=12000)
    return pair.results()
