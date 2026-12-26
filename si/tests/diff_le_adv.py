"""Build advertising PDUs in the actual two-bank radio packet pools."""

import itertools

from diff_le import EXCHANGE, PAYLOAD, RADIOS, SLOTS, slot_pair
from machine import require

LOCAL = b"local!"
PEER = b"remote"
ADVERT = bytes(range(31))
SCAN = ADVERT[::-1]


def compare(elf, app):
    pair = slot_pair(elf, app)
    pair.windows += ((PAYLOAD, 256),)
    schedule, data, scan, packet = PAYLOAD, PAYLOAD+32, PAYLOAD+64, PAYLOAD+128
    slot = pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
    for kind, local, peer, length in itertools.product((*range(8), 255), (0, 1), (0, 1), (0, 1, 31)):
        for cpu in pair.both:
            cpu.write(RADIOS+360, "B6sB6s", local, LOCAL, peer, PEER)
            cpu.store(data, ADVERT)
            cpu.store(packet, b"\xff"*64)
        pair.call("le_adv_packet", 0x1E1A396, RADIOS, packet, kind, length, data)
        header, size = pair.factory.read(packet+12, "HB")
        if kind in (0, 1, 2, 6):
            body = LOCAL + (PEER if kind == 1 else ADVERT[:length])
            expected = 0xFF00 | kind | (local << 6) | ((peer if kind == 1 else 1) << 7)
            require(header == expected and size == len(body), "PDU header and address flags")
            require(pair.factory.load(packet+16, size) == body, "PDU payload")
        else:
            require(pair.factory.load(packet, 64) == b"\xff"*64, "Unsupported PDU")

    for bank in (0, 1):
        for cpu in pair.both:
            cpu.write(RADIOS+102+bank, "B", 0xA1)
        for expected in (1, 0):
            result = pair.call("le_rx_refill", 0x1E18CC8, RADIOS, bank, result=True)
            require(result == expected, "Receive DMA ownership")
        address, = pair.factory.read(RADIOS+376+4*bank, "I")
        require(pair.factory.read(RADIOS+30+2*bank, "H") == (address+25-EXCHANGE,), "RX pointer")
    pair.call("le_slot_close", 0x1E19FE8, slot, budget=20000)

    for kind, period, channels in itertools.product((0, 1, 2, 6), (6, 10, 11, 160), (1, 5, 7)):
        slot = pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
        require(slot == SLOTS, "Slot reuse")
        length = period % 32
        for cpu in pair.both:
            cpu.write(schedule, "HH4B", period, 2, channels.bit_count(), channels, period & 3, kind)
            cpu.write(schedule+8, "6s6s", LOCAL, PEER)
            cpu.write(data, "B31s", length, ADVERT)
            cpu.write(scan, "B31s", 31-length, SCAN)
            cpu.anchors[0, 8] = 0
        for command, args in ((2, (1, schedule+8)), (3, (0, schedule+14)), (21, (data,)), (22, (scan,))):
            pair.call("le_control", 0x1E19960, slot, command, *args)
        status = pair.call("le_adv_start", 0x1E1A444, slot, schedule, result=True, budget=20000)
        require(status == 0, "Advertising started")
        require(pair.factory.anchors[0, 8] == (0xC000 if kind != 2 and period >= 11 else 0), "Timeout")
        for bank, address in enumerate(pair.factory.read(RADIOS+384, "II")):
            header, size = pair.factory.read(address+12, "HB")
            payload = PEER if kind == 1 else SCAN[:31-length] if bank else ADVERT[:length]
            require(header == 0x40 | (4 if bank and kind != 1 else kind), "Advertising packet type")
            require(pair.factory.load(address+16, size) == LOCAL + payload, "Advertising buffer")
        pair.call("le_slot_close", 0x1E19FE8, slot, budget=20000)

    # Exhaust one pool at a time. The caller still owns the slot and
    # must close it to release any buffers allocated before the failure.
    for tx, size in ((0, 2350), (0, 1890), (1, 4630), (1, 4560)):
        occupied = pair.call("le_dma_alloc", 0x1E0E4D2, tx, size, result=True)
        require(occupied, "Reservation")
        slot = pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
        status = pair.call("le_adv_start", 0x1E1A444, slot, schedule, result=True, budget=20000)
        require(status == 0xFFFFFFFE, "Out of DMA buffers")
        pair.call("le_slot_close", 0x1E19FE8, slot, budget=20000)
        pair.call("le_dma_release", 0x1E0E4FE, occupied)
    return pair.results()
