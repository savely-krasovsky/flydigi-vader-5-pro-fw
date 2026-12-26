"""Two-bank BR/EDR transmit completion and ACL fragmentation in exchange RAM."""

from itertools import product

from diff_discovery import DESCRIPTOR
from diff_lmp_release import connected
from machine import require


def enqueue(pair, link, size, llid, flags=bytes(6)):
    packet = pair.call("transmit_alloc", 0x1E1CB4C, size, result=True)
    for cpu in pair.both:
        cpu.store(packet, flags)
        cpu.write(packet+6, "BBH", llid, 3, size)
        cpu.store(packet+24, (bytes(range(256))*5)[:size])
    pair.call("radio_enqueue", 0x1E220DE, link, packet)
    return packet


def fill(pair, link, frame, toggle=0, ready=3):
    for cpu in pair.both:
        cpu.write(frame+15, "B", toggle)
        cpu.write(frame+90, "BB", 0x40 | (ready & 1), 0x80 | (ready >> 1))
    pair.call("radio_fill_tx", 0x1E222D0, link, budget=50000)
    return pair.factory.read(link+264, "II")


def compare(elf, app):
    pair, link = connected(elf, app)
    frame, = pair.factory.read(link+228, "I")
    lengths = (1, 17, 18, 27, 28, 54, 55, 83, 84, 121, 122, 183, 184, 224, 225, 339,
               340, 367, 368, 552, 553, 679, 680, 1021, 1022)
    for edr, slots, length in product((0, 8), (1, 3, 5), lengths):
        for cpu in pair.both:
            cpu.write(frame+12, "B", edr)
            cpu.write(link+185, "B", slots)
            cpu.write(link+19, "B", 1)
        packet = enqueue(pair, link, length, 2)
        maximum = {0: (27, 183, 339), 8: (83, 552, 1021)}[edr][slots//2]
        remaining = length
        toggle = length & 1
        for _ in range(24):
            banks = fill(pair, link, frame, toggle)
            if not any(banks):
                break
            for bank in (toggle, toggle ^ 1):
                if not banks[bank]:
                    continue
                require(banks[bank] == packet, "Both banks use the same ACL buffer")
                header, = pair.factory.read(frame+36+2*bank, "H")
                size = min(remaining, maximum)
                require(header >> 3 == size, "Slot-limited fragment")
                require(header & 3 == (2 if remaining == length else 1), "Start or continuation")
                remaining -= size
        require(not remaining and not any(banks), "Release after the last fragment")
        require(pair.call("radio_tx_empty", 0x1E2258C, link, result=True), "Both banks idle")
    return pair.results()


def compare_control(elf, app):
    pair, link = connected(elf, app)
    frame, = pair.factory.read(link+228, "I")
    for cpu in pair.both:
        cpu.write(link+185, "B", 1)
        cpu.write(link+44, "B", 7)
    queued = enqueue(pair, link, 17, 1)
    require(not pair.call("radio_tx_empty", 0x1E2258C, link, result=True), "Held user queue")
    packet = enqueue(pair, link, 4, 3, bytes([6, 7, 5, 10, 5, 5]))
    for cpu in pair.both:
        cpu.store(packet+24, bytes([255, 1, 127, 11]))
        cpu.write(link+19, "B", 1)
        cpu.write(link+39, "B", 1)
    require(fill(pair, link, frame) == (0, 0), "Reentrant transmit ignored")
    for cpu in pair.both:
        cpu.write(link+39, "B", 0)
    for ready in (0, 2):
        require(fill(pair, link, frame, ready=ready) == (0, 0), "Wait for current bank")
    require(fill(pair, link, frame) == (packet, queued), "Control precedes data")
    require(fill(pair, link, frame, ready=1) == (0, queued), "Control completed first")
    require(pair.factory.read(link+185, "B") == (5,), "Slot count after send")
    require(pair.factory.read(frame+12, "B")[0] & 8, "EDR enabled")
    require(fill(pair, link, frame, 1, 2) == (0, 0), "User completion")
    for _ in range(2):
        pair.call("task_wait", 0x2646, DESCRIPTOR, result=True)
    return pair.results()
