"""Compare Flashplay ATT input and touch notifications at the ACL router."""

from itertools import product
from random import Random
from struct import pack_into

from board import CONTROLLER, INPUT
from diff_kernel import KernelPair
from machine import MEMCPY, Machine, require

DELAY = 0x2930
COPY, PACKET = 0x19000, 0x19200


class Notifications(Machine):
    def __init__(self, **options):
        super().__init__(**options)
        self.hook(self.symbols.get("malloc", 0x1E2E53E), self.allocate)
        self.hook(self.symbols.get("free", 0x1E2E340), self.release)
        self.hook(self.symbols.get("controller_route_acl", 0x1E184DC), self.route)

    replace_header = False

    def run(self, count):
        if not self.replace_header:
            return super().run(count)
        steps = super().run(1)
        if self.read(PACKET+1, "B") == (0x34,):
            self.write(CONTROLLER+194, "H", 0x0256)
        if self.read(PACKET+7, "B") == (0x78,):
            self.write(CONTROLLER+204, "H", 0x9abc)
            self.replace_header = False
        return steps

    def allocate(self, size, *_):
        address = COPY if not self.events else PACKET
        self.events.append(("allocate", address, size))
        return address

    def release(self, address, *_):
        self.events.append(("release", address))

    def route(self, address, size, *_):
        length, = self.read(address+2, "H")
        require(address == PACKET+1 and size == length+3, "Router length convention")
        self.events.append(("route", size, self.load(address-1, length+5)))


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 6712), (DELAY, 1), (COPY, 1024)), Notifications)
    a, b = pair.both
    rng = Random(0x1E0735E)
    require(a.read(DELAY, "B") == b.read(DELAY, "B") == (30,), "Initial touch delay")

    def check(queued, subscribed, handle):
        require(a.events == b.events, "Allocation, routing and release order")
        if not queued:
            require(not a.events, "Suppressed report")
            return
        require(a.events[:2] == [("allocate", COPY, 512), ("allocate", PACKET, 512)], "Two buffers")
        if not subscribed:
            require(a.events[2:] == [("release", COPY)], "Unsubscribed input retains packet buffer")
            return
        require(a.events[3:] == [("release", PACKET), ("release", COPY)], "Release buffers")
        packet = a.events[2][2]
        require(packet[0] == 2 and packet[9:12] == bytes((0x1b, handle, 0)), "ATT notification")
        return packet[12:]

    for length, subscribed, touch in product((0, 1, 8, 16, 20, 23, 64, 128), (0, 1), (0, 1)):
        payload = rng.randbytes(length)
        for cpu in pair.both:
            cpu.store(INPUT, payload)
            cpu.write(CONTROLLER+468, "B", subscribed)
            cpu.write(CONTROLLER+194, "H", 0x50)
            cpu.write(CONTROLLER+204, "H", 4)
        name, entry = ("att_notify_touch", 0x1E0F62E) if touch else ("att_notify_input", 0x1E0F594)
        pair.call(name, entry, INPUT, length, result=True)
        actual = check(True, touch or subscribed, 0x17 if touch else 0x27)
        if touch or subscribed:
            require(actual == payload, "Notification payload")

    # The first copy takes the full length. The second drops its high
    # byte, independently of the two additions for the protocol headers.
    for length, touch in product((248, 249, 252, 253, 255, 256, 257, 381, 500), (False, True)):
        payload = bytes(i % 251 + 1 for i in range(length))
        for cpu in pair.both:
            cpu.store(INPUT, payload)
            cpu.store(COPY, bytes(1024))
            cpu.write(CONTROLLER+468, "B", 1)
            cpu.write(CONTROLLER+194, "H", 0x0134)
            cpu.write(CONTROLLER+204, "H", 0x7856)
        name, entry = ("att_notify_touch", 0x1E0F62E) if touch else ("att_notify_input", 0x1E0F594)
        pair.call(name, entry, INPUT, length, result=True, budget=12000)
        attribute = 0x17 if touch else 0x27
        header = bytes((2, 0x34, 0x21, (length+7) & 255, 0, (length+3) & 255, 0,
                        0x56, 0x78, 0x1b, attribute, 0))
        require(a.load(COPY, 512) == payload.ljust(512, b"\0"), "Staged ATT value")
        expected = header + payload[:length & 255]
        require(a.load(PACKET, 512) == expected.ljust(512, b"\0"), "ATT copy length")
        require(a.events == b.events and
                a.events[2] == ("route", header[3]+3, expected[:header[3]+5]),
                "Wrapped ACL delivery")

    # Both little-endian fields are sampled one byte at a time.
    for name, entry in (("att_notify_input", 0x1E0F594), ("att_notify_touch", 0x1E0F62E)):
        for cpu in pair.both:
            cpu.store(PACKET, bytes(512))
            cpu.write(CONTROLLER+194, "H", 0x0134)
            cpu.write(CONTROLLER+204, "H", 0x5678)
            cpu.replace_header = True
        pair.call(name, entry, INPUT, 1, result=True)
        require(a.events == b.events and a.read(PACKET+1, "H") == (0x2234,) and
                a.read(PACKET+7, "H") == (0x9a78,), "Live notification header")

    for cpu in pair.both:
        cpu.write(CONTROLLER+194, "H", 0x50)
        cpu.write(CONTROLLER+204, "H", 4)

    for ready, outstanding, subscribed, lock, pressed in product(
            (0, 1, 2), (0, 1, 4, 5, 6, 255), (0, 1), (0, 1, 2), (0, 1, 2)):
        state = bytearray(rng.randbytes(6712))
        state[91], state[5], state[468] = ready, outstanding, subscribed
        state[3058], state[3059] = lock, pressed
        pack_into("<HH", state, 3060, 0xffab, 0xbcde)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
        pair.call("flashplay_send_direct", 0x1E0735E)
        payload = check(ready and outstanding < 5, subscribed, 0x27)
        if payload:
            require(payload[:4] == state[712:716] and payload[8] == state[711] & 127, "Raw axes and buttons")
            require(payload[14:17] == (b"\xab\xef\xcd" if lock == 1 else bytes(3)), "12-bit origin")
            require(payload[-2:] == b"\xfe\x00", "Direct report marker")

    # Buttons are latched before the first ROM copy. Triggers are read
    # after the axes, and the gyro pair is sampled after both copies.
    for offset, lock in product((712, 716), (0, 1)):
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6712))
            cpu.write(CONTROLLER + 91, "B", 1)
            cpu.write(CONTROLLER + 468, "B", 1)
            cpu.write(CONTROLLER + 708, "I4B2BHH", 0x87654321, 1, 2, 3, 4, 5, 6, 7, 8)
            cpu.write(CONTROLLER + 3058, "B", lock)

            def new_sample(dst, src, size, extra, device=cpu):
                result = device.copy(dst, src, size, extra)
                if src == CONTROLLER + offset:
                    device.write(CONTROLLER + 708, "I4B2BHH", 0, 0, 0, 0, 0, 9, 10, 0xabcd, 0xfedc)
                return result

            cpu.hook(MEMCPY, new_sample)
        pair.call("flashplay_send_direct", 0x1E0735E)
        payload = check(True, True, 0x27)
        triggers = (9, 10) if offset == 712 else (5, 6)
        expected = bytes((1, 2, 3, 4, 0x21, 0x43, *triggers, 7, 0x65, 0, 0xcd, 0xcb, 0xed))
        require(payload[:14] == expected, "Direct sample copy order")
        for cpu in pair.both:
            cpu.hook(MEMCPY, cpu.copy)

    for i in range(40):
        payload = rng.randbytes(16)
        for cpu in pair.both:
            cpu.store(INPUT, payload)
            cpu.write(CONTROLLER+468, "B", 0)
            cpu.write(CONTROLLER+5, "B", max(0, i-30))
        pair.call("flashplay_send_touch", 0x1E08486, INPUT)
        result = check(30 <= i < 35, True, 0x17)
        if result:
            require(result == payload, "Touch report bypasses input subscription")
    return pair.results()


def compare_heap(elf, app):
    from memory import Stacks

    heap = 0x4FB8
    pair = KernelPair(elf, app, ((heap, 12), (0x117A8, 8), (CONTROLLER, 6712)), Stacks)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.write(CONTROLLER+91, "B", 1)
        cpu.write(CONTROLLER+468, "B", 0)
    # Prime the real allocator before measuring the cost of a dropped report.
    address = pair.call("malloc", 0x1E2E53E, 16, result=True)
    pair.call("free", 0x1E2E340, address)
    initial, = pair.factory.read(heap+8, "I")
    for i in range(7):
        pair.call("flashplay_send_direct", 0x1E0735E, budget=10000)
        available, = pair.factory.read(heap+8, "I")
        count = min(i+1, 5)
        require(initial-available == 520*count, "Retained 512-byte buffer with allocator overhead")
        require(pair.factory.read(CONTROLLER+5, "B") == (count,), "LE flow limit")
    return pair.results()
