"""Two-bank BR/EDR transmit completion and ACL fragmentation in exchange RAM."""

from itertools import product

from diff_discovery import DATA, DESCRIPTOR
from diff_lmp_release import DecoderPort, connected
from diff_radio_rx import expect_radio_assert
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
    pair, link = connected(elf, app, DecoderPort)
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
    for toggle in (0, 1):
        split_completion(pair, link, frame, toggle)
    return pair.results()


def split_completion(pair, link, frame, first):
    # Only the bank selected by the hardware toggle can start the next
    # fragment. Completions may still retire the other bank independently.
    for cpu in pair.both:
        cpu.write(frame+12, "B", 0)
        cpu.write(link+185, "B", 1)
    packet = enqueue(pair, link, 55, 2)
    other = first ^ 1
    single = (packet, 0) if first == 0 else (0, packet)
    require(fill(pair, link, frame, first, 1 << other) == (0, 0), "Wait for the selected bank")
    require(fill(pair, link, frame, first, 1 << first) == single, "Start first bank")
    require(fill(pair, link, frame, first, 1 << other) == single, "No out-of-order fragment")
    require(pair.factory.read(packet+10, "H") == (27,), "Only one fragment submitted")
    require(fill(pair, link, frame, other, 1 << other) == (packet, packet), "Shared packet")
    require(fill(pair, link, frame, first, 1 << first) == (packet, packet), "Final fragment")
    header, = pair.factory.read(frame+36+2*first, "H")
    require(header >> 3 == 1 and header & 3 == 1, "One-byte continuation")
    require(fill(pair, link, frame, first, 1 << other) == single, "Retain the final fragment")
    require(fill(pair, link, frame, first, 1 << first) == (0, 0), "Release on last completion")
    require(pair.call("radio_tx_empty", 0x1E2258C, link, result=True), "Both banks released")


def flush_test_data(pair, link, frame):
    # The two banks may be fragments of a single packet. A test control
    # command releases it once, drains queued ACL data and resets both banks.
    for cpu in pair.both:
        cpu.write(frame+12, "B", 0)
        cpu.write(link+185, "B", 1)
    pending = enqueue(pair, link, 48, 2)
    require(fill(pair, link, frame) == (pending, pending), "Both banks owned by one packet")
    controls = pair.factory.read(frame+32, "HH")
    for cpu in pair.both:
        cpu.write(link+276, "I", DATA)
    for size in (8, 24):
        enqueue(pair, link, size, 2)
    command = enqueue(pair, link, 4, 3)
    require(pair.factory.read(link+264, "II") == (0, 0), "Pending fragments released")
    require(pair.factory.read(link+248, "II") == (link+248, link+248), "User queue empty")
    require(pair.factory.read(frame+32, "HH") == tuple(c & 0x80b0 | 0x4000 for c in controls),
            "Both transmit controls restored")
    require(pair.call("transmit_front", 0x1E1CF02, link+240, result=True) == command,
            "Only the test command is pending")


def torn_snapshot(pair, link, frame):
    # A DMA handoff between the two toggle reads invalidates both free bits.
    # The next stable pass must still find the queued control and user packets.
    mirror = 0x30000
    for first in (0, 1):
        traces = []
        for cpu in pair.both:
            cpu.write(link+228, "I", mirror)
            accesses = []
            traces.append(accesses)

            def observe(address, width, write, value, cpu=cpu, trace=accesses):
                pos = address - mirror
                if not 0 <= pos <= 180 - width:
                    return cpu.mmio(address, width, write, value)
                require(not write, "Stale TX snapshot changed a DMA descriptor")
                trace.append((pos, width))
                if pos == 15 and len(trace) > 1:
                    return first ^ 1
                return int.from_bytes(cpu.load(frame+pos, width), "little")

            cpu.cpu.set_mmio(observe)
        require(fill(pair, link, frame, first) == (0, 0), "Submitted during TX handoff")
        for cpu in pair.both:
            cpu.cpu.set_mmio(cpu.mmio)
            cpu.write(link+228, "I", frame)
            require(not cpu.read(link+39, "B")[0] & 1, "TX busy latch after handoff")
        expected = [(15, 1), (90, 1), (91, 1), (32, 2), (34, 2), (15, 1)]
        require(traces[0] == traces[1] == expected, f"TX snapshot read order {traces}")


def compare_rejected(elf, app):
    from collections import Counter

    counts, coverage = Counter(), set()
    for llid, slots, flags, reason in ((2, 0, 0, "zero slot budget"),
                                       (0, 1, 0, "reserved LLID"),
                                       (3, 1, 4, "TWS control packet")):
        pair, link = connected(elf, app, DecoderPort)
        frame, = pair.factory.read(link+228, "I")
        packet = enqueue(pair, link, 12, llid)
        for cpu in pair.both:
            cpu.write(frame+15, "B", 0)
            cpu.write(frame+90, "BB", 1, 1)
            cpu.write(link+19, "B", 1)
            cpu.write(link+39, "B", flags)
            cpu.write(link+185, "B", slots)
        expect_radio_assert(pair, "radio_fill_tx", 0x1E222D0, link, reason=reason)
        for cpu in pair.both:
            require(cpu.read(link+264, "II") == (0, 0), "Rejected packet owns a TX bank")
            require(cpu.read(packet+10, "H") == (0,), "Rejected packet advanced")
        cases, offsets = pair.results()
        counts.update(cases)
        coverage.update(offsets)
    return counts, coverage


def compare_control(elf, app):
    pair, link = connected(elf, app, DecoderPort)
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
    torn_snapshot(pair, link, frame)
    for ready in (0, 2):
        require(fill(pair, link, frame, ready=ready) == (0, 0), "Wait for current bank")
    require(fill(pair, link, frame) == (packet, queued), "Control precedes data")
    require(fill(pair, link, frame, ready=1) == (0, queued), "Control completed first")
    require(pair.factory.read(link+185, "B") == (5,), "Slot count after send")
    require(pair.factory.read(link+43, "B")[0] & 4, "Unsniff completion signaled to timer")
    require(pair.factory.read(frame+12, "B")[0] & 8, "EDR enabled")
    require(fill(pair, link, frame, 1, 2) == (0, 0), "User completion")
    for _ in range(2):
        pair.call("task_wait", 0x2646, DESCRIPTOR, result=True)
    flush_test_data(pair, link, frame)
    return pair.results()
