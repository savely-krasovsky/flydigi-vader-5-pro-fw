"""Exercise both BR/EDR transmit slots and control and user queues."""

import itertools
import random

from addresses import at, field, size
from baseband import CONTROL, EXCHANGE, FRAME, LINK, Radio, TX, USER, transmit_bits
from kernel import SCHEDULER_WINDOWS
from machine import require
from test_diff_kernel import KernelPair

WINDOWS = ((at("acl_rx_pool"), size("acl_rx_pool")),
           (at("acl_rx_quotas"), size("acl_rx_quotas")), (at("acl_tx_ready"), size("acl_tx_ready")),
           (LINK, 2048), *SCHEDULER_WINDOWS)
CONNECTIONS = at("connections"), size("connections")


class BasebandPair(KernelPair):
    def check(self, name):
        super().check(name)
        self.compare_pool(name, EXCHANGE, size("acl_tx_pool"), retained=transmit_bits)


def test_baseband(elf, app):
    pair = BasebandPair(elf, app, WINDOWS, Radio)
    rng = random.Random(0x1E220DE)
    for slot in (0, 1):
        for offset in (0, 1, 24, 72, 3612, 0x7FFE):
            initial = rng.randbytes(size("RadioFrame"))
            for machine in pair.both:
                machine.store(FRAME, initial)
            for length in (0, 1, 17, 255, 1021):
                for channel in (1, 2, 3):
                    kind = rng.randrange(16)
                    pair.call("radio_tx_prepare", FRAME, slot, EXCHANGE+offset,
                              length, channel, kind)
                    pair.call("radio_tx_clear", FRAME, slot)
    require(pair.factory.reads == pair.rebuilt.reads == 360, "Exchange base reads")

    # A remap between range checking and programming the DMA descriptor
    # affects the pointer stored in both slots.
    for machine in pair.both:
        def remap(address, width, write, value, machine=machine):
            base = machine.mmio(address, width, write, value)
            return base if machine.reads & 1 else base+32

        machine.cpu.set_mmio(remap)
        machine.write(FRAME + field("RadioFrame.link_control"), "HH", 0xBFDF, 0x7F6D)
    for slot in (0, 1):
        pair.call("radio_tx_prepare", FRAME, slot, at("acl_tx_pool", "[20]"), 17, 3, 6)
    for machine in pair.both:
        machine.cpu.set_mmio(machine.mmio)
        require(machine.reads == 364 and
                machine.read(FRAME + field("RadioFrame.tx_pointer"), "HH") == (48, 48),
                "TX descriptors use the second exchange base")
        require(machine.read(FRAME + field("RadioFrame.link_control[0]"), "4H") ==
                (0xC096, 0x4026, 143, 143),
                "TX keeps link flags and packs length, flow and LLID")

    pair.call("bulk_start")

    def allocate(channel):
        packet = pair.call("transmit_alloc", 17, result=True)
        for machine in pair.both:
            machine.write(packet + field("TransmitPacket.llid"), "B", channel)
        return packet

    def enqueue(link, packet):
        pair.call("radio_enqueue", link, packet, budget=20000)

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
        front = pair.call("transmit_front", head, result=True)
        require(front == packet, "Normal ACL and control queues stay independent")
        pair.call("transmit_release", packet)
    require(pair.factory.read(FRAME + field("RadioFrame.link_control"), "HH") == (0xC096, 0x4026),
            "Normal frame retained")

    for case in ("none", "first", "second", "both", "shared"):
        for machine in pair.both:
            machine.write(LINK + field("RadioLink.test"), "I", LINK+512)
        queued = []
        for channel in (1, 2, 1, 1):
            queued.append(allocate(channel))
            enqueue(LINK, queued[-1])
        first = allocate(2) if case in ("first", "both", "shared") else 0
        second = allocate(1) if case in ("second", "both") else 0
        for machine in pair.both:
            machine.write(TX, "II", first, first if case == "shared" else second)
        front = pair.call("transmit_front", USER, result=True)
        require(front == queued[0], "ACL user FIFO")
        control = allocate(3)
        enqueue(LINK, control)
        require(pair.factory.read(FRAME + field("RadioFrame.link_control"), "HH") ==
                (0xC090, 0x4020) and
                pair.factory.read(TX, "II") == (0, 0), "DUT resets both transmit banks")
        for head, value in ((CONTROL, control), (USER, 0)):
            front = pair.call("transmit_front", head, result=True)
            require(front == value, "Control queue in test mode")
        pair.call("transmit_release", control)
        largest = pair.call("lbuf_free_space", EXCHANGE, result=True)
        require(largest == 3000, "TX packets leaked")
    return pair.results()


def test_lmp(elf, app):
    first, second = at("connections", "[0]"), at("connections", "[1]")
    fmt, data = LINK+1024, LINK+1152
    pair = BasebandPair(elf, app, (*WINDOWS, CONNECTIONS), Radio)
    for case in itertools.product(range(4), repeat=4):
        handles, sync, flags, detaching = case
        for machine in pair.both:
            for index, address in enumerate((first, second)):
                bit = 1 << index
                machine.write(address + field("LmpConnection.detaching"), "B", detaching & bit)
                machine.write(address + field("LmpConnection.state"), "I", 8 if flags & bit else 4)
                machine.write(address + field("LmpConnection.handle"), "H", handles & bit)
                machine.write(address + field("LmpConnection.link"), "I",
                              LINK if handles & bit else 0)
                machine.write(address + field("LmpConnection.esco"), "I", data if sync & bit else 0)
        present = pair.call("lmp_has_esco", result=True)
        require(present == int(bool(sync)), "One-byte eSCO status across both links")
        pair.call("lmp_active_esco", result=True)
        pair.call("lmp_detach_idle", result=True)
        pair.call("lmp_find", LINK, result=True)
    for machine in pair.both:
        machine.store(first, bytes(size("connections")))
        machine.write(first + field("LmpConnection.link"), "I", LINK)
        machine.store(data, bytes(range(64)))
    pair.call("bulk_start")
    for role, transaction in itertools.product((0, 1, 2), (0, 1)):
        for machine in pair.both:
            machine.write(first, "B", transaction)
            machine.write(first + field("LmpConnection.role"), "B", role)
        for op, bit in (("lmp_request", role == 1), ("lmp_response", transaction)):
            for descriptor, args in (
                    ("1", (0x62,)), ("V11", (5, 0x0E, 0x13)), ("P111", (1, 5, 6)),
                    ("D11", (2, 3)), ("S11", (4, 5)), ("A1c08", (6, data)),
                    ("eEvVMPSDGA1C016", (0, 1, 0xFE, 4, 5, 0x82, data)),
                    ("Vb04", (4, 2, 3, 4, 5)), ("v1LB", (5, 0x32, 16, data))):
                for machine in pair.both:
                    machine.store(fmt, descriptor.encode()+b"\0")
                pair.call(op, first, fmt, *args)
                packet = pair.call("transmit_front", CONTROL, result=True)
                require(packet, "Missing LMP packet")
                if descriptor == "1":
                    opcode, = pair.factory.read(packet + field("TransmitPacket.data[0]"), "B")
                    require(opcode == args[0] | bit, "LMP transaction")
                pair.call("transmit_release", packet)
    for cpu in pair.both:
        cpu.write(first + field("LmpConnection.handle"), "H", 9)
        cpu.write(first + field("LmpConnection.role"), "B", 0)
        cpu.store(at("hci_info", "features[1]"), bytes(range(8)))
    for name, arg, payload in (
            ("lmp_request_features", first,
             b"\x4e"+pair.factory.load(at("hci_info", "features"), 8)),
            ("lmp_read_version", 9, bytes.fromhex("4a 0a d605 bb22")),
            ("lmp_request_extended_features", first,
             b"\xfe\x03\x01\x01"+bytes(range(8)))):
        pair.call(name, arg)
        packet = pair.call("transmit_front", CONTROL, result=True)
        require(packet and
                pair.factory.load(packet + field("TransmitPacket.data"), len(payload)) == payload,
                name)
        pair.call("transmit_release", packet)
    for _ in range(2):
        pair.call("lmp_setup_complete", first)
        pair.call("lmp_detach", first, 0x13)
        pair.call("lmp_detach", second, 0x16)
    return pair.results()


def test_acl(elf, app):
    first, second = at("connections", "[0]"), at("connections", "[1]")
    packet, esco = LINK+1024, LINK+384
    pair = BasebandPair(elf, app, (*WINDOWS, CONNECTIONS), Radio)
    pair.call("bulk_start")
    for machine in pair.both:
        machine.write(second + field("LmpConnection.handle"), "H", 0x356)
        machine.write(second + field("LmpConnection.link"), "I", LINK)
        machine.write(second + field("LmpConnection.esco"), "I", esco)
        machine.write(esco + field("EscoConnection.handle"), "B", 0x42)
    for handle in (0, 1, 0x42, 0x356, 0x1356, 0xFFFF):
        pair.call("lmp_by_handle", handle, result=True)
        pair.call("lmp_by_esco", handle, result=True)
    rng = random.Random(0x1E1FFBA)
    for flags in range(16):
        for length in (0, 1, 27, 251, 672):
            data = rng.randbytes(length)
            for handle in (0, 0x333, 0x356):
                for machine in pair.both:
                    machine.write(packet, "HH", flags << 12 | handle, length)
                    machine.store(packet+4, data)
                pair.call("lmp_send_acl", packet, length+4)
                tx = pair.call("transmit_front", USER, result=True)
                require(bool(tx) == (handle == 0x356), "BR/EDR connection lookup")
                if tx:
                    require(pair.factory.read(tx + field("TransmitPacket.event_after"),
                                              "BxxBxHH") ==
                            (10, 1 if flags == 1 else 2, length, 0), "TX descriptor")
                    require(pair.factory.load(tx + field("TransmitPacket.data"), length) == data,
                            "ACL payload")
                    pair.call("transmit_release", tx)
    for kind in (0, 1, 2):
        for machine in pair.both:
            machine.write(esco + field("EscoConnection.link_type"), "BxxxB", kind, 0x34)
        for handle in (0, 1, 0x42):
            pair.call("classic_disconnect", handle, 0x13, result=True)
            tx = pair.call("transmit_front", CONTROL, result=True)
            require(bool(tx) == (handle == 0x42), "Synchronous disconnect")
            if tx:
                expected = (b"\xfe\x0d" if kind == 2 else b"\x58") + b"\x34\x16"
                require(pair.factory.load(tx + field("TransmitPacket.data"), len(expected)) ==
                        expected, "Audio removal PDU")
                require(pair.factory.read(second + field("LmpConnection.step"), "B") ==
                        (85 if kind == 2 else 83,),
                        "Synchronous link step")
                pair.call("transmit_release", tx)

    # The registry reset clears both records, including the last eSCO association.
    for machine in pair.both:
        machine.write(first + field("LmpConnection.handle"), "H", 1)
    pair.call("lmp_reset_connections")
    require(pair.factory.load(*CONNECTIONS) == bytes(size("connections")),
            "Clear both Classic connections")
    for handle in (1, 0x356):
        require(not pair.call("lmp_by_handle", handle, result=True), "ACL released")
    require(not pair.call("lmp_by_esco", 0x42, result=True), "eSCO released")
    return pair.results()
