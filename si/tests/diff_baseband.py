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


def compare_lmp(elf, app):
    import itertools

    first, second = 0x11394, 0x11424
    fmt, data = LINK+1024, LINK+1152
    pair = KernelPair(elf, app, (*WINDOWS, (first, 288)), Radio)
    for case in itertools.product(range(4), repeat=4):
        handles, sync, flags, detaching = case
        for machine in pair.both:
            for index, address in enumerate((first, second)):
                bit = 1 << index
                machine.write(address+4, "B", detaching & bit)
                machine.write(address+80, "I", 8 if flags & bit else 4)
                machine.write(address+88, "H", handles & bit)
                machine.write(address+116, "I", LINK if handles & bit else 0)
                machine.write(address+124, "I", data if sync & bit else 0)
        pair.call("lmp_has_esco", 0x1E1CE4E, result=True)
        pair.call("lmp_active_esco", 0x1E1CED8, result=True)
        pair.call("lmp_detach_idle", 0x1E1F058, result=True)
        pair.call("lmp_find", 0x1E1DDE6, LINK, result=True)
    for machine in pair.both:
        machine.store(first, bytes(288))
        machine.write(first+116, "I", LINK)
        machine.store(data, bytes(range(64)))
    pair.call("bulk_start", 0x1E1F90C)
    for role, transaction in itertools.product((0, 1, 2), (0, 1)):
        for machine in pair.both:
            machine.write(first, "B", transaction)
            machine.write(first+42, "B", role)
        for op, pc, bit in (("lmp_request", 0x1E1CC72, role == 1),
                            ("lmp_response", 0x1E1CCBA, transaction)):
            for descriptor, args in (
                    ("1", (0x62,)), ("V11", (5, 0x0E, 0x13)), ("P111", (1, 5, 6)),
                    ("D11", (2, 3)), ("S11", (4, 5)), ("A1c08", (6, data)),
                    ("eEvVMPSDGA1C016", (0, 1, 0xFE, 4, 5, 0x82, data)),
                    ("Vb04", (4, 2, 3, 4, 5)), ("v1LB", (5, 0x32, 16, data))):
                for machine in pair.both:
                    machine.store(fmt, descriptor.encode()+b"\0")
                pair.call(op, pc, first, fmt, *args)
                packet = pair.call("transmit_front", 0x1E1CF02, CONTROL, result=True)
                require(packet, "Missing LMP packet")
                if descriptor == "1":
                    opcode, = pair.factory.read(packet+24, "B")
                    require(opcode == args[0] | bit, "LMP transaction")
                pair.call("transmit_release", 0x1E1CC3C, packet)
    for _ in range(2):
        pair.call("lmp_setup_complete", 0x1E1CE9C, first)
        pair.call("lmp_detach", 0x1E1CE70, first, 0x13)
        pair.call("lmp_detach", 0x1E1CE70, second, 0x16)
    return pair.results()
