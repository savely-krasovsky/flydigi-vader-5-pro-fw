"""LE link callbacks across the ISR, controller worker and timer task."""

from diff_le import LAYER, PAYLOAD, RADIOS, SLOTS
from diff_le_adv import advertising_pair
from machine import require

CALLBACKS = 0x1E1A898
FAILED = 0x1E1AACE
APPLY_CHANNELS = 0x1E1AA40


def link_pair(elf, app):
    pair = advertising_pair(elf, app)
    pair.windows += ((LAYER, 556), (0x4EAC, 4))
    for cpu in pair.both:
        cpu.write(LAYER+16, "I", 0x4D40)
        cpu.write(LAYER+36, "II", LAYER+36, LAYER+36)
    pair.call("packet_pool_init", 0x1E0ED9E, LAYER+44, 512, result=True)
    for cpu in pair.both:
        cpu.write(LAYER, "II", LAYER+44, LAYER+44)
    return pair


def new_link(pair):
    slot = pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
    link = pair.call("le_alloc_checked", 0x1E0E624, 304, result=True)
    for cpu in pair.both:
        cpu.write(link, "I", slot)
        cpu.write(link+52, "BB", 6, 1)
        cpu.write(link+112, "H", 0x50)
        cpu.write(link+28, "HHH5s", 30, 2, 400, b"\x81\x20\x20\x11\x0f")
        cpu.write(link+40, "H", 115)
        cpu.write(LAYER+32, "HB", 1, 1)
        for offset in (124, 220, 228, 236):
            cpu.write(link+offset, "II", link+offset, link+offset)
        cpu.write(RADIOS+338, "B", 7)
    pair.call("list_add_tail", 0x1E0E274, link+44, LAYER+36)
    pair.call("le_set_callbacks", 0x1E1A0BA, RADIOS, link, CALLBACKS)
    return link


def compare(elf, app):
    pair = link_pair(elf, app)
    link = new_link(pair)
    require(pair.factory.read(CALLBACKS, "III") == pair.rebuilt.read(CALLBACKS, "III"),
            "LE callbacks must be bound to their original slots")
    pair.call("le_after_event", 0x1E1AC70, link, FAILED, 6)
    pair.call("le_at_event", 0x1E1AC4C, link, APPLY_CHANNELS, 4)
    for event in (65535, 0, 1, 2, 3, 4, 5):
        pair.call("le_link_event", 0x1E1AB96, link, event)
    require(pair.factory.read(link+228, "II") == (link+228, link+228), "Channel update dispatched")
    for cpu in pair.both:
        cpu.write(PAYLOAD+8, "HB", 0x10, 0)
        cpu.write(LAYER+29, "BB", 0, 5)
    pair.call("le_link_received", 0x1E1AAD2, link, PAYLOAD)
    require(pair.factory.read(link+52, "B") == (7,), "First packet establishes link")
    require(pair.factory.read(link+236, "II") == (link+236, link+236), "Deadline cancelled")
    require(pair.factory.read(RADIOS+332, "I") == (280,), "Narrow tracking window")
    require(pair.factory.read(LAYER+29, "BB") == (0, 5), "Empty continuation")
    for llid in range(4):
        for length in (0, 1, 27, 251):
            for cpu in pair.both:
                cpu.write(PAYLOAD+8, "HBxH", llid << 4, length, llid << 4)
                cpu.write(LAYER+29, "BB", 0, 5)
            pair.call("le_link_received", 0x1E1AAD2, link, PAYLOAD)
            pair.call("le_link_sent", 0x1E1AB6C, link, PAYLOAD)
    require(pair.factory.read(link+116, "II") == (8, 4), "Data and control acknowledgements")
    for i in range(12):
        pair.call("le_consume_sent", 0x1E0E908, link + (116 if i < 8 else 120))
    for role in (0, 1):
        for cpu in pair.both:
            cpu.write(link+53, "B", role)
            cpu.write(link+108, "I", 3)
            cpu.write(link+25, "B", 2)
            cpu.write(RADIOS+338, "B", 6+role)
        pair.call("le_apply_update", 0x1E1A924, link)
        pair.call("le_link_received", 0x1E1AAD2, link, PAYLOAD)
        require(pair.factory.read(RADIOS+332, "I") == (280*role,), "Window after update")
    for instant in (0, 1, 32767, 32768, 65535):
        pair.call("le_after_event", 0x1E1AC70, link, FAILED, instant)
        pair.call("le_at_event", 0x1E1AC4C, link, APPLY_CHANNELS, instant)
        pair.call("le_link_event", 0x1E1AB96, link, 65534)
    for cpu in pair.both:
        cpu.write(link+108, "I", 1)
    pair.call("le_apply_update", 0x1E1A924, link)
    pair.call("le_close", 0x1E1B26C, link, budget=40000)
    require(pair.factory.read(LAYER+32, "HB") == (0, 0), "Connection handle released")
    require(pair.factory.read(SLOTS, "I") == (0,), "Slot released")
    return pair.results()
