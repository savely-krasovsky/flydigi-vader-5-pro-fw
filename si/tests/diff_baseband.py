"""Exercise both BR/EDR transmit slots and control and user queues."""

import random

from baseband import CONTROL, EXCHANGE, FRAME, LINK, Radio, TX, USER
from diff_kernel import KernelPair
from kernel import SCHEDULER_WINDOWS
from machine import require

WINDOWS = ((EXCHANGE, 15360), (0x114C4, 88), (LINK, 2048), *SCHEDULER_WINDOWS)


def compare(elf, app):
    pair = KernelPair(elf, app, WINDOWS, Radio)
    rng = random.Random(0x1E220DE)
    for slot in (0, 1):
        for offset in (0, 1, 24, 72, 3612, 0x7FFE):
            initial = rng.randbytes(180)
            for machine in pair.both:
                machine.store(FRAME, initial)
            for length in (0, 1, 17, 255, 1021):
                for channel in (1, 2, 3):
                    kind = rng.randrange(16)
                    pair.call("radio_tx_prepare", 0x1E22280, FRAME, slot, EXCHANGE+offset,
                              length, channel, kind)
                    pair.call("radio_tx_clear", 0x1E222BC, FRAME, slot)
    require(pair.factory.reads == pair.rebuilt.reads == 360, "Exchange base reads")

    pair.call("bulk_start", 0x1E1F90C)

    def allocate(channel):
        packet = pair.call("transmit_alloc", 0x1E1CB4C, 17, result=True)
        for machine in pair.both:
            machine.write(packet+6, "B", channel)
        return packet

    def enqueue(link, packet):
        pair.call("radio_enqueue", 0x1E220DE, link, packet, budget=20000)

    enqueue(0, allocate(1))
    enqueue(LINK+1024, allocate(2))  # A link without a frame.
    enqueue(LINK, 0)
    for case in ("none", "first", "second", "both", "shared"):
        for machine in pair.both:
            machine.write(LINK+276, "I", LINK+512)
        queued = []
        for channel in (1, 2, 1, 1):
            queued.append(allocate(channel))
            enqueue(LINK, queued[-1])
        first = allocate(2) if case in ("first", "both", "shared") else 0
        second = allocate(1) if case in ("second", "both") else 0
        for machine in pair.both:
            machine.write(TX, "II", first, first if case == "shared" else second)
        front = pair.call("transmit_front", 0x1E1CF02, USER, result=True)
        require(front == queued[0], "ACL user FIFO")
        control = allocate(3)
        enqueue(LINK, control)
        for head, value in ((CONTROL, control), (USER, 0)):
            front = pair.call("transmit_front", 0x1E1CF02, head, result=True)
            require(front == value, "Control queue in test mode")
        pair.call("transmit_release", 0x1E1CC3C, control)
        largest = pair.call("buffer_largest", 0x1E2AF84, EXCHANGE, result=True)
        require(largest == 3000, "TX packets leaked")
    return pair.results()
