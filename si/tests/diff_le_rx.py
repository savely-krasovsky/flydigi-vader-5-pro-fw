"""Radio receive descriptors, packet pool trimming and IRQ 38."""

import random

from diff_le import EXCHANGE, RADIOS, SLOTS, slot_pair
from diff_le_adv import LOCAL, PEER
from diff_le_link import CALLBACKS, connect_request, link_pair, start_advertising
from machine import require

RX_IRQ = 38


def descriptor(cpu, bank, status, adv, data, radio=RADIOS):
    cpu.write(radio+56+2*bank, "H", status)
    cpu.write(radio+38+2*bank, "H", adv)
    cpu.write(radio+42+2*bank, "H", data)
    cpu.write(radio+52, "H", 17)
    cpu.write(radio+88, "H", 0xFEDC)


def receive_buffer(cpu, bank, radio=RADIOS):
    packet, = cpu.read(radio+376+4*bank, "I")
    offset, = cpu.read(radio+30+2*bank, "H")
    require(packet+25 == offset+EXCHANGE, "DMA descriptor does not point at packet data")
    return packet


def pop(pair, radio=RADIOS):
    return pair.call("le_queue_pop", 0x1E0E5D6, radio+392, result=True)


def check_trim_limit(elf, app, capacity):
    # The descriptor requests 61 bytes. With the receive header this rounds
    # to 92 bytes. A free tail needs strictly more than a second pool header.
    class RxAssertion(Exception):
        pass

    def asserted(*args):
        raise RxAssertion

    pair = slot_pair(elf, app)
    pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
    packet = pair.call("le_rx_alloc", 0x1E18CAE, capacity, result=True)
    block, = pair.factory.read(packet-8, "H")
    require(block == ((capacity+28+24+3) & ~3), "Allocated receive block")
    for cpu in pair.both:
        cpu.write(RADIOS+338, "B", 6)
        descriptor(cpu, 0, 1, 0, 61 << 8 | 2)
    if block < 92+24:
        # A size reaching the whole block asserts in the pool. A request
        # overlapping just the header returns NULL to the RX handler.
        for cpu in pair.both:
            cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), asserted)
            try:
                cpu.call(cpu.symbols.get("le_rx_frame", 0x1E18D4E), SLOTS, packet, 0)
            except RxAssertion:
                continue
            raise AssertionError("Missing RX size assertion")
        pair.check("LE RX size assertion")
    else:
        pair.call("le_rx_frame", 0x1E18D4E, SLOTS, packet, 0)
        require(pop(pair) == packet, "Trim preserves the DMA address")
        expected = 92+24 if block > 92+48 else block
        require(pair.factory.read(packet-8, "H") == (expected,), "Receive block after trim")
        pair.call("le_dma_release", 0x1E0E596, packet)
        pair.call("le_slot_close", 0x1E19FE8, SLOTS, budget=20000)
    return pair.results()


def compare(elf, app):
    pair = slot_pair(elf, app)
    pair.call("le_slot_open", 0x1E1A170, result=True, budget=20000)
    # A directed advertisement targets the second address on the wire.
    # With privacy off, both its bytes and RxAdd have to match the initiator.
    for bank in (0, 1):
        for kind, target in ((0, LOCAL), (1, PEER), (1, LOCAL)):
            packet = pair.call("le_rx_alloc", 0x1E18CAE, 255, result=True)
            for cpu in pair.both:
                cpu.write(RADIOS+338, "B", 3)
                cpu.write(RADIOS+488, "B", 0)
                cpu.write(RADIOS+360, "B6sB6s", 1, LOCAL, 0, PEER)
                cpu.store(packet+25, PEER + target)
                descriptor(cpu, bank, 1, 1 | kind << 7, 12 << 8)
            pair.call("le_rx_frame", 0x1E18D4E, SLOTS, packet, bank)
            accepted = kind == 1 and target == LOCAL
            require(pop(pair) == (packet if accepted else 0), "Directed advertising target")
            if accepted:
                pair.call("le_dma_release", 0x1E0E596, packet)

    rng = random.Random(0x18D4E)
    for case in range(512):
        packet = pair.call("le_rx_alloc", 0x1E18CAE, 255, result=True)
        require(packet, "Packet recycled")
        bank, state, status = case & 1, (1, 3, 6, 7)[case % 4], rng.randrange(16)
        if case % 3:
            status = 1
        adv, flags = rng.randrange(256), rng.randrange(256)
        length = (0, 1, 4, 27, 30, 31, 128, 222, 226, 231, 232, 251, 255)[case % 13]
        payload = rng.randbytes(255)
        for cpu in pair.both:
            cpu.store(packet+25, payload)
            cpu.write(packet+8, "H", 0xFFFF)
            cpu.write(RADIOS+338, "B", state)
            cpu.write(RADIOS+488, "B", (case >> 3) & 1)
            cpu.write(RADIOS+360, "B6sB6s", 1, payload[6:12], 1, payload[:6])
            descriptor(cpu, bank, status | bank << 8, adv, length << 8 | flags)
        pair.call("le_rx_frame", 0x1E18D4E, SLOTS, packet, bank)
        queued = pop(pair)
        if queued:
            require(queued == packet and status == 1, "Only valid packets enter the queue")
            require(pair.factory.read(queued+10, "BBH") == (length, 17, 0xFEDC), "Receive metadata")
            require(pair.factory.load(queued+25, length) == payload[:length], "Payload preserved")
            pair.call("le_dma_release", 0x1E0E596, queued)
    pair.call("le_slot_close", 0x1E19FE8, SLOTS, budget=20000)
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
    from diff_le_adv import command

    # Advertising publishes a null DMA offset on allocation failure.
    # The just-completed buffer must still reach the receive queue.
    start_advertising(pair, 0)
    for bank in (0, 1):
        held = []
        for _ in range(10):
            address = pair.call("le_rx_alloc", 0x1E18CAE, 255, result=True)
            if not address:
                break
            held.append(address)
        require(0 < len(held) < 10, "RX pool exhaustion")
        for cpu in pair.both:
            cpu.write(RADIOS+16, "H", 1-bank)
            packet = receive_buffer(cpu, bank)
            descriptor(cpu, bank, 1, 0x43, 12 << 8)
            cpu.store(packet+25, PEER + LOCAL)
        interrupt(pair)
        require(pair.factory.read(RADIOS+376+4*bank, "I") == (0,), "No replacement buffer")
        require(pair.factory.read(RADIOS+30+2*bank, "H") == (0,), "Clear the DMA offset")
        require(pop(pair) == packet, "Last completed packet")
        pair.call("le_dma_release", 0x1E0E596, packet)
        for address in reversed(held):
            pair.call("le_dma_release", 0x1E0E596, address)
    command(pair, 10, b"\0")


def compare_irq(elf, app):
    pair = link_pair(elf, app)
    enable_rx(pair)
    check_advertising_exhaustion(pair)
    start_advertising(pair, 0)
    for bank in (0, 1):
        for cpu in pair.both:
            cpu.write(RADIOS+16, "H", 1-bank)
            packet = receive_buffer(cpu, bank)
            descriptor(cpu, bank, 1, 0x43, 12 << 8)
            cpu.store(packet+25, PEER + LOCAL)
        interrupt(pair)
        require(pop(pair) == packet and pair.factory.load(RADIOS+368, 6) == PEER, "Scan request")
        pair.call("le_dma_release", 0x1E0E596, packet)

    for cpu in pair.both:
        cpu.write(RADIOS+16, "H", 0)
        packet = receive_buffer(cpu, 1)
        descriptor(cpu, 1, 1, 0x45, 34 << 8)
        connect_request(cpu, packet, 1, PEER, 5)
    interrupt(pair)
    link, callbacks = pair.factory.read(RADIOS+472, "II")
    require(callbacks == CALLBACKS and pair.factory.read(link+52, "B") == (6,), "CONNECT_IND")
    require(pop(pair) == packet, "Queued request")
    pair.call("le_peripheral_connected", 0x1E1BA66, link, packet, budget=30000)
    require(pair.factory.read(0xEFCE, "B") == (255,), "Registry byte after IRQ and registration")
    pair.call("le_dma_release", 0x1E0E596, packet)
    for bank in (0, 1):
        for ready in (0, 1, 2, 3):
            for cpu in pair.both:
                cpu.write(RADIOS+16, "H", bank)
                cpu.write(RADIOS+102, "BB", ready & 1, ready >> 1)
                buffers = [receive_buffer(cpu, b) for b in range(2)]
                for b in range(2):
                    descriptor(cpu, b, 0x101, 0, (13 << 8) | 2)
                    cpu.store(buffers[b]+25, bytes([b])*13)
            interrupt(pair)
            for b in (bank, 1-bank):
                if ready & (1 << b):
                    require(pop(pair) == buffers[b], "RX bank order")
                    pair.call("le_dma_release", 0x1E0E596, buffers[b])
            require(not pop(pair), "No duplicate packets")
    require(pair.factory.read(link+52, "B") == (7,), "Established")
    pair.call("le_close", 0x1E1B26C, link, budget=30000)
    return pair.results()


def compare_delivery(elf, app):
    import itertools
    from diff_kernel import KernelPair
    from diff_le import DMA, LINK, RadioDma, start_dma

    pair = KernelPair(elf, app, DMA, RadioDma)
    start_dma(pair)
    queue, callback = RADIOS+392, 0x1DF4200
    for cpu in pair.both:
        cpu.write(queue, "II", queue, queue)
        cpu.write(RADIOS+472, "I", LINK)
        cpu.write(RADIOS+419, "B", 7)
        cpu.write(RADIOS+424, "I", 0x12345678)
        cpu.store(RADIOS+428, bytes(range(24)))

        def receive(context, packet, *_, device=cpu):
            length, = device.read(packet+10, "B")
            device.events.append((context, packet, device.load(packet+25, length)))
        cpu.hook(callback, receive)
    pair.call("le_rx_deliver", 0x1E19E34, RADIOS, callback)
    require(not pair.factory.events, "Delivery on an empty queue")
    for role, llid, enabled, size in itertools.product((6, 7), range(4), range(2),
                                                       (0, 1, 27, 251)):
        length = size + 4 if size and enabled else size
        packet = pair.call("le_rx_alloc", 0x1E18CAE, length, result=True)
        data = bytes(range(length))
        for cpu in pair.both:
            cpu.write(RADIOS+338, "B", role)
            cpu.write(RADIOS+416, "B", enabled)
            cpu.write(packet+8, "HB", llid << 4, length)
            cpu.store(packet+25, data)
            cpu.io.clear()
        pair.call("le_queue_push", 0x1E0E598, queue, packet)
        pair.call("le_rx_deliver", 0x1E19E34, RADIOS, callback)
        pair.factory.check_dma(pair.rebuilt)
        output = bytes(range(255, 255-size, -1)) if enabled else data
        require(pair.factory.events[-1] == (LINK, packet, output), "RX callback payload")
        if llid in (1, 2):
            pair.call("le_dma_release", 0x1E0E596, packet)
    return pair.results()
