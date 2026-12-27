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

    # A remap between range checking and programming the DMA descriptor
    # affects the pointer stored in both slots.
    for machine in pair.both:
        def remap(address, width, write, value, machine=machine):
            base = machine.mmio(address, width, write, value)
            return base if machine.reads & 1 else base+32

        machine.cpu.set_mmio(remap)
        machine.write(FRAME+32, "HH", 0xBFDF, 0x7F6D)
    for slot in (0, 1):
        pair.call("radio_tx_prepare", 0x1E22280, FRAME, slot, EXCHANGE+80, 17, 3, 6)
    for machine in pair.both:
        machine.cpu.set_mmio(machine.mmio)
        require(machine.reads == 364 and machine.read(FRAME+24, "HH") == (48, 48),
                "TX descriptors use the second exchange base")
        require(machine.read(FRAME+32, "4H") == (0xC096, 0x4026, 143, 143),
                "TX keeps link flags and packs length, flow and LLID")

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
    # An ordinary control packet leaves user data and the current
    # packet type in both TX banks alone. Only DUT mode clears them.
    user = allocate(2)
    control = allocate(3)
    enqueue(LINK, user)
    enqueue(LINK, control)
    for head, packet in ((USER, user), (CONTROL, control)):
        front = pair.call("transmit_front", 0x1E1CF02, head, result=True)
        require(front == packet, "Normal ACL and control queues stay independent")
        pair.call("transmit_release", 0x1E1CC3C, packet)
    require(pair.factory.read(FRAME+32, "HH") == (0xC096, 0x4026), "Normal frame retained")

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
        require(pair.factory.read(FRAME+32, "HH") == (0xC090, 0x4020) and
                pair.factory.read(TX, "II") == (0, 0), "DUT resets both transmit banks")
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
        present = pair.call("lmp_has_esco", 0x1E1CE4E, result=True)
        require(present == int(bool(sync)), "One-byte eSCO status across both links")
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
    for cpu in pair.both:
        cpu.write(first+88, "H", 9)
        cpu.write(first+42, "B", 0)
        cpu.store(0x4DD9, bytes(range(8)))
    for name, pc, arg, payload in (
            ("lmp_request_features", 0x1E1E952, first, b"\x4e"+pair.factory.load(0x4DD1, 8)),
            ("lmp_read_version", 0x1E200BC, 9, bytes.fromhex("4a 0a d605 bb22")),
            ("lmp_request_extended_features", 0x1E1E988, first, b"\xfe\x03\x01\x01"+bytes(range(8)))):
        pair.call(name, pc, arg)
        packet = pair.call("transmit_front", 0x1E1CF02, CONTROL, result=True)
        require(packet and pair.factory.load(packet+24, len(payload)) == payload, name)
        pair.call("transmit_release", 0x1E1CC3C, packet)
    for _ in range(2):
        pair.call("lmp_setup_complete", 0x1E1CE9C, first)
        pair.call("lmp_detach", 0x1E1CE70, first, 0x13)
        pair.call("lmp_detach", 0x1E1CE70, second, 0x16)
    return pair.results()


def compare_acl(elf, app):
    first, second = 0x11394, 0x11424
    packet = LINK+1024
    pair = KernelPair(elf, app, (*WINDOWS, (first, 288)), Radio)
    pair.call("bulk_start", 0x1E1F90C)
    for machine in pair.both:
        machine.write(second+88, "H", 0x356)
        machine.write(second+116, "I", LINK)
        machine.write(second+124, "I", LINK+384)
        machine.write(LINK+384, "B", 0x42)
    for handle in (0, 1, 0x42, 0x356, 0x1356, 0xFFFF):
        pair.call("lmp_by_handle", 0x1E1FF94, handle, result=True)
        pair.call("lmp_by_esco", 0x1E2000E, handle, result=True)
    rng = random.Random(0x1E1FFBA)
    for flags in range(16):
        for length in (0, 1, 27, 251, 672):
            data = rng.randbytes(length)
            for handle in (0, 0x333, 0x356):
                for machine in pair.both:
                    machine.write(packet, "HH", flags << 12 | handle, length)
                    machine.store(packet+4, data)
                pair.call("lmp_send_acl", 0x1E1FFBA, packet, length+4)
                tx = pair.call("transmit_front", 0x1E1CF02, USER, result=True)
                require(bool(tx) == (handle == 0x356), "BR/EDR connection lookup")
                if tx:
                    require(pair.factory.read(tx+3, "BxxBxHH") ==
                            (10, 1 if flags == 1 else 2, length, 0), "TX descriptor")
                    require(pair.factory.load(tx+24, length) == data, "ACL payload")
                    pair.call("transmit_release", 0x1E1CC3C, tx)
    for kind in (0, 1, 2):
        for machine in pair.both:
            machine.write(LINK+386, "BxxxB", kind, 0x34)
        for handle in (0, 1, 0x42):
            pair.call("classic_disconnect", 0x1E20036, handle, 0x13, result=True)
            tx = pair.call("transmit_front", 0x1E1CF02, CONTROL, result=True)
            require(bool(tx) == (handle == 0x42), "Synchronous disconnect")
            if tx:
                expected = (b"\xfe\x0d" if kind == 2 else b"\x58") + b"\x34\x16"
                require(pair.factory.load(tx+24, len(expected)) == expected, "Audio removal PDU")
                require(pair.factory.read(second+41, "B") == (85 if kind == 2 else 83,),
                        "Synchronous link step")
                pair.call("transmit_release", 0x1E1CC3C, tx)

    # The registry reset clears both records, including the last eSCO association.
    for machine in pair.both:
        machine.write(first+88, "H", 1)
    pair.call("lmp_reset_connections", 0x1E1F95C)
    require(pair.factory.load(first, 288) == bytes(288), "Clear both Classic connections")
    for handle in (1, 0x356):
        require(not pair.call("lmp_by_handle", 0x1E1FF94, handle, result=True), "ACL released")
    require(not pair.call("lmp_by_esco", 0x1E2000E, 0x42, result=True), "eSCO released")
    return pair.results()
