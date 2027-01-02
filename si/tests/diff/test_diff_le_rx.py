"""Radio receive descriptors, packet pool trimming and IRQ 38."""

import itertools
import random

from addresses import at, field, size
from machine import require
from test_diff_le import (DMA, EXCHANGE, LINK, RADIOS, SLOTS, DmaPair, RadioDma, le_radio, slot_pair,
                          start_dma)
from test_diff_le_adv import LOCAL, PEER, command
from test_diff_le_link import CALLBACKS, connect_request, link_pair, start_advertising

RX_IRQ = 38
HEADER, PAYLOAD = field("LeReceive.header"), field("LeReceive.payload")


def descriptor(cpu, bank, status, adv, data, radio=RADIOS):
    frame = radio + field("LeRadio.frame")
    cpu.write(frame + field(f"LeFrame.rx{bank}_status"), "H", status)
    cpu.write(frame + field(f"LeFrame.rx{bank}_adv"), "H", adv)
    cpu.write(frame + field(f"LeFrame.rx{bank}_data"), "H", data)
    cpu.write(frame + field("LeFrame.last_channel"), "H", 17)
    cpu.write(frame + field("LeFrame.event_count"), "H", 0xFEDC)


def receive_buffer(cpu, bank, radio=RADIOS):
    packet, = cpu.read(radio + field(f"LeRadio.rx[{bank}]"), "I")
    offset, = cpu.read(radio + field(f"LeRadio.frame.rx{bank}_pointer"), "H")
    require(packet+PAYLOAD == offset+cpu.at(EXCHANGE),
            "DMA descriptor does not point at packet data")
    return EXCHANGE + (packet - cpu.at(EXCHANGE))


def pop(pair, radio=RADIOS):
    return pair.call("le_queue_pop", radio + field("LeRadio.received"), result=True)


# The length of the block that holds a packet of the pool.
LENGTH = field("Packet.length") - size("Packet")


def check_trim_limit(elf, app, capacity):
    # The descriptor requests 61 bytes. With the receive header this rounds
    # to 92 bytes. A free tail needs strictly more than a second pool header.
    class RxAssertion(Exception):
        pass

    def asserted(*args):
        raise RxAssertion

    pair = slot_pair(elf, app)
    pair.call("le_slot_open", result=True, budget=20000)
    packet = pair.call("le_rx_alloc", capacity, result=True)
    block, = pair.factory.read(packet + LENGTH, "H")
    require(block == ((capacity+28+24+3) & ~3), "Allocated receive block")
    for cpu in pair.both:
        cpu.write(le_radio("state"), "B", 6)
        descriptor(cpu, 0, 1, 0, 61 << 8 | 2)
    if block < 92+24:
        # A size reaching the whole block asserts in the pool. A request
        # overlapping just the header returns NULL to the RX handler.
        for cpu in pair.both:
            cpu.hook("cpu_assert_debug", asserted)
            try:
                cpu.call("le_rx_frame", SLOTS, packet, 0)
            except RxAssertion:
                continue
            raise AssertionError("Missing RX size assertion")
        pair.check("LE RX size assertion")
    else:
        pair.call("le_rx_frame", SLOTS, packet, 0)
        require(pop(pair) == packet, "Trim preserves the DMA address")
        expected = 92+24 if block > 92+48 else block
        require(pair.factory.read(packet + LENGTH, "H") == (expected,), "Receive block after trim")
        pair.call("le_dma_release", packet)
        pair.call("le_slot_close", SLOTS, budget=20000)
    return pair.results()


def test_le_rx(elf, app):
    pair = slot_pair(elf, app)
    pair.call("le_slot_open", result=True, budget=20000)
    # A directed advertisement targets the second address on the wire.
    # With privacy off, both its bytes and RxAdd have to match the initiator.
    for bank in (0, 1):
        for kind, target in ((0, LOCAL), (1, PEER), (1, LOCAL)):
            packet = pair.call("le_rx_alloc", 255, result=True)
            for cpu in pair.both:
                cpu.write(le_radio("state"), "B", 3)
                cpu.write(le_radio("privacy"), "B", 0)
                cpu.write(le_radio("local.kind"), "B6sB6s", 1, LOCAL, 0, PEER)
                cpu.store(packet+PAYLOAD, PEER + target)
                descriptor(cpu, bank, 1, 1 | kind << 7, 12 << 8)
            pair.call("le_rx_frame", SLOTS, packet, bank)
            accepted = kind == 1 and target == LOCAL
            require(pop(pair) == (packet if accepted else 0), "Directed advertising target")
            if accepted:
                pair.call("le_dma_release", packet)

    rng = random.Random(0x18D4E)
    for case in range(512):
        packet = pair.call("le_rx_alloc", 255, result=True)
        require(packet, "Packet recycled")
        bank, state, status = case & 1, (1, 3, 6, 7)[case % 4], rng.randrange(16)
        if case % 3:
            status = 1
        adv, flags = rng.randrange(256), rng.randrange(256)
        length = (0, 1, 4, 27, 30, 31, 128, 222, 226, 231, 232, 251, 255)[case % 13]
        payload = rng.randbytes(255)
        for cpu in pair.both:
            cpu.store(packet+PAYLOAD, payload)
            cpu.write(packet+HEADER, "H", 0xFFFF)
            cpu.write(le_radio("state"), "B", state)
            cpu.write(le_radio("privacy"), "B", (case >> 3) & 1)
            cpu.write(le_radio("local.kind"), "B6sB6s", 1, payload[6:12], 1, payload[:6])
            descriptor(cpu, bank, status | bank << 8, adv, length << 8 | flags)
        pair.call("le_rx_frame", SLOTS, packet, bank)
        queued = pop(pair)
        if queued:
            require(queued == packet and status == 1, "Only valid packets enter the queue")
            require(pair.factory.read(queued + field("LeReceive.length"), "BBH") ==
                    (length, 17, 0xFEDC), "Receive metadata")
            require(pair.factory.load(queued+PAYLOAD, length) == payload[:length],
                    "Payload preserved")
            pair.call("le_dma_release", queued)
    pair.call("le_slot_close", SLOTS, budget=20000)
    counts, coverage = pair.results()
    for capacity in (33, 37, 41, 57, 61, 85, 89):
        added, visited = check_trim_limit(elf, app, capacity)
        counts.update(added)
        coverage.update(visited)
    return counts, coverage


def enable_rx(pair):
    for cpu in pair.both:
        cpu.regs[20] = 1 << 8


def interrupt(pair):
    for cpu in pair.both:
        cpu.interrupt(RX_IRQ, budget=100000)
    pair.check("LE RX interrupt")


def check_advertising_exhaustion(pair):
    # Advertising publishes a null DMA offset on allocation failure.
    # The just-completed buffer must still reach the receive queue.
    start_advertising(pair, 0)
    for bank in (0, 1):
        held = []
        for _ in range(10):
            address = pair.call("le_rx_alloc", 255, result=True)
            if not address:
                break
            held.append(address)
        require(0 < len(held) < 10, "RX pool exhaustion")
        for cpu in pair.both:
            cpu.write(le_radio("frame.rx_toggle"), "H", 1-bank)
            packet = receive_buffer(cpu, bank)
            descriptor(cpu, bank, 1, 0x43, 12 << 8)
            cpu.store(packet+PAYLOAD, PEER + LOCAL)
        interrupt(pair)
        require(pair.factory.read(le_radio(f"rx[{bank}]"), "I") == (0,), "No replacement buffer")
        require(pair.factory.read(le_radio(f"frame.rx{bank}_pointer"), "H") == (0,),
                "Clear the DMA offset")
        require(pop(pair) == packet, "Last completed packet")
        pair.call("le_dma_release", packet)
        for address in reversed(held):
            pair.call("le_dma_release", address)
    command(pair, 10, b"\0")


def test_irq(elf, app):
    pair = link_pair(elf, app)
    enable_rx(pair)
    check_advertising_exhaustion(pair)
    start_advertising(pair, 0)
    for bank in (0, 1):
        for cpu in pair.both:
            cpu.write(le_radio("frame.rx_toggle"), "H", 1-bank)
            packet = receive_buffer(cpu, bank)
            descriptor(cpu, bank, 1, 0x43, 12 << 8)
            cpu.store(packet+PAYLOAD, PEER + LOCAL)
        interrupt(pair)
        require(pop(pair) == packet and pair.factory.load(le_radio("peer.address"), 6) == PEER,
                "Scan request")
        pair.call("le_dma_release", packet)

    for cpu in pair.both:
        cpu.write(le_radio("frame.rx_toggle"), "H", 0)
        packet = receive_buffer(cpu, 1)
        descriptor(cpu, 1, 1, 0x45, 34 << 8)
        connect_request(cpu, packet, 1, PEER, 5)
    interrupt(pair)
    link, callbacks = pair.factory.read(le_radio("context"), "II")
    require(callbacks == CALLBACKS and pair.factory.read(link + field("LeLink.state"), "B") == (6,),
            "CONNECT_IND")
    require(pop(pair) == packet, "Queued request")
    pair.call("le_peripheral_connected", link, packet, budget=30000)
    require(pair.factory.read(at("le_layer", "count"), "B") == (255,),
            "Registry byte after IRQ and registration")
    pair.call("le_dma_release", packet)
    for bank in (0, 1):
        for ready in (0, 1, 2, 3):
            for cpu in pair.both:
                cpu.write(le_radio("frame.rx_toggle"), "H", bank)
                cpu.write(le_radio("frame.rx0_control"), "BB", ready & 1, ready >> 1)
                buffers = [receive_buffer(cpu, b) for b in range(2)]
                for b in range(2):
                    descriptor(cpu, b, 0x101, 0, (13 << 8) | 2)
                    cpu.store(buffers[b]+PAYLOAD, bytes([b])*13)
            interrupt(pair)
            for b in (bank, 1-bank):
                if ready & (1 << b):
                    require(pop(pair) == buffers[b], "RX bank order")
                    pair.call("le_dma_release", buffers[b])
            require(not pop(pair), "No duplicate packets")
    require(pair.factory.read(link + field("LeLink.state"), "B") == (7,), "Established")
    pair.call("le_close", link, budget=30000)
    return pair.results()


def test_delivery(elf, app):
    pair = DmaPair(elf, app, DMA, RadioDma)
    start_dma(pair)
    queue, callback = le_radio("received"), 0x1DF4200
    for cpu in pair.both:
        cpu.write(queue, "II", queue, queue)
        cpu.write(le_radio("context"), "I", LINK)
        cpu.write(le_radio("rx_counter_high"), "B", 7)
        cpu.write(le_radio("rx_counter"), "I", 0x12345678)
        cpu.store(le_radio("iv"), bytes(range(24)))

        def receive(context, packet, *_, device=cpu):
            length, = device.read(packet + field("LeReceive.length"), "B")
            device.events.append((context, device.origin(packet), device.load(packet+PAYLOAD, length)))
        cpu.hook(callback, receive)
    pair.call("le_rx_deliver", RADIOS, callback)
    require(not pair.factory.events, "Delivery on an empty queue")
    for role, llid, enabled, plain in itertools.product((6, 7), range(4), range(2),
                                                       (0, 1, 27, 251)):
        length = plain + 4 if plain and enabled else plain
        packet = pair.call("le_rx_alloc", length, result=True)
        data = bytes(range(length))
        for cpu in pair.both:
            cpu.write(le_radio("state"), "B", role)
            cpu.write(le_radio("rx_enabled"), "B", enabled)
            cpu.write(packet+HEADER, "HB", llid << 4, length)
            cpu.store(packet+PAYLOAD, data)
            cpu.io.clear()
        pair.call("le_queue_push", queue, packet)
        pair.call("le_rx_deliver", RADIOS, callback)
        pair.factory.check_dma(pair.rebuilt)
        output = bytes(range(255, 255-plain, -1)) if enabled else data
        require(pair.factory.events[-1] == (LINK, packet, output), "RX callback payload")
        if llid in (1, 2):
            pair.call("le_dma_release", packet)
    return pair.results()
