"""Compare Flashplay ATT input and touch notifications at the ACL router."""

from itertools import product
from random import Random
from struct import pack_into

from addresses import at, field, size
from board import CONTROLLER, CONTROLLER_SIZE, INPUT, controller
from machine import MEMCPY, Machine, require
from memory import Stacks
from test_diff_kernel import KernelPair

DELAY = at("touch_delay")
COPY, PACKET = 0x19000, 0x19200


class Notifications(Machine):
    def __init__(self, **options):
        super().__init__(**options)
        self.hook("malloc", self.allocate)
        self.hook("free", self.release)
        self.hook("controller_route_acl", self.route)

    replace_header = False

    def run(self, count):
        if not self.replace_header:
            return super().run(count)
        steps = super().run(1)
        if self.read(PACKET+1, "B") == (0x34,):
            self.write(controller("le_handle"), "H", 0x0256)
        if self.read(PACKET+7, "B") == (0x78,):
            self.write(controller("att_channel"), "H", 0x9abc)
            self.replace_header = False
        return steps

    def allocate(self, length, *_):
        address = COPY if not self.events else PACKET
        self.events.append(("allocate", address, length))
        return address

    def release(self, address, *_):
        self.events.append(("release", address))

    def route(self, address, size, *_):
        length, = self.read(address+2, "H")
        require(address == PACKET+1 and size == length+3, "Router length convention")
        self.events.append(("route", size, self.load(address-1, length+5)))


def test_flashplay(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, CONTROLLER_SIZE), (DELAY, 1), (COPY, 1024)),
                      Notifications)
    a, b = pair.both
    rng = Random(0x1E0735E)
    require(a.read(DELAY, "B") == b.read(DELAY, "B") == (30,), "Initial touch delay")

    def check(queued, subscribed, handle):
        require(a.events == b.events, "Allocation, routing and release order")
        if not queued:
            require(not a.events, "Suppressed report")
            return
        require(a.events[:2] == [("allocate", COPY, 512), ("allocate", PACKET, 512)],
                "Two buffers")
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
            cpu.write(controller("le_subscribed"), "B", subscribed)
            cpu.write(controller("le_handle"), "H", 0x50)
            cpu.write(controller("att_channel"), "H", 4)
        name = "att_notify_touch" if touch else "att_notify_input"
        pair.call(name, INPUT, length, result=True)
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
            cpu.write(controller("le_subscribed"), "B", 1)
            cpu.write(controller("le_handle"), "H", 0x0134)
            cpu.write(controller("att_channel"), "H", 0x7856)
        name = "att_notify_touch" if touch else "att_notify_input"
        pair.call(name, INPUT, length, result=True, budget=12000)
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
    for name in ("att_notify_input", "att_notify_touch"):
        for cpu in pair.both:
            cpu.store(PACKET, bytes(512))
            cpu.write(controller("le_handle"), "H", 0x0134)
            cpu.write(controller("att_channel"), "H", 0x5678)
            cpu.replace_header = True
        pair.call(name, INPUT, 1, result=True)
        require(a.events == b.events and a.read(PACKET+1, "H") == (0x2234,) and
                a.read(PACKET+7, "H") == (0x9a78,), "Live notification header")

    for cpu in pair.both:
        cpu.write(controller("le_handle"), "H", 0x50)
        cpu.write(controller("att_channel"), "H", 4)

    buttons, axes = (field(f"Controller.flashplay_input.{name}") for name in ("buttons", "axes"))
    anchor = field("Controller.mapping.anchor")
    for ready, outstanding, subscribed, lock, pressed in product(
            (0, 1, 2), (0, 1, 4, 5, 6, 255), (0, 1), (0, 1, 2), (0, 1, 2)):
        state = bytearray(rng.randbytes(CONTROLLER_SIZE))
        state[field("Controller.interrupt_state")] = ready
        state[field("Controller.le_outstanding")] = outstanding
        state[field("Controller.le_subscribed")] = subscribed
        pack_into("<BBHH", state, anchor, lock, pressed, 0xffab, 0xbcde)
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
        pair.call("flashplay_send_direct")
        payload = check(ready and outstanding < 5, subscribed, 0x27)
        if payload:
            require(payload[:4] == state[axes:axes+4] and payload[8] == state[buttons+3] & 127,
                    "Raw axes and buttons")
            require(payload[14:17] == (b"\xab\xef\xcd" if lock == 1 else bytes(3)),
                    "12-bit origin")
            require(payload[-2:] == b"\xfe\x00", "Direct report marker")

    # Buttons are latched before the first ROM copy. Triggers are read
    # after the axes, and the gyro pair is sampled after both copies.
    for copied, lock in product(("axes", "triggers"), (0, 1)):
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(CONTROLLER_SIZE))
            cpu.write(controller("interrupt_state"), "B", 1)
            cpu.write(controller("le_subscribed"), "B", 1)
            cpu.write(controller("flashplay_input"), "I4B2BHH",
                      0x87654321, 1, 2, 3, 4, 5, 6, 7, 8)
            cpu.write(controller("mapping.anchor"), "B", lock)

            def new_sample(dst, src, length, extra, device=cpu):
                result = device.copy(dst, src, length, extra)
                if src == device.at(controller(f"flashplay_input.{copied}")):
                    device.write(controller("flashplay_input"), "I4B2BHH",
                                 0, 0, 0, 0, 0, 9, 10, 0xabcd, 0xfedc)
                return result

            cpu.hook(MEMCPY, new_sample)
        pair.call("flashplay_send_direct")
        payload = check(True, True, 0x27)
        triggers = (9, 10) if copied == "axes" else (5, 6)
        expected = bytes((1, 2, 3, 4, 0x21, 0x43, *triggers, 7, 0x65, 0, 0xcd, 0xcb, 0xed))
        require(payload[:14] == expected, "Direct sample copy order")
        for cpu in pair.both:
            cpu.hook(MEMCPY, cpu.copy)

    for i in range(40):
        payload = rng.randbytes(16)
        for cpu in pair.both:
            cpu.store(INPUT, payload)
            cpu.write(controller("le_subscribed"), "B", 0)
            cpu.write(controller("le_outstanding"), "B", max(0, i-30))
        pair.call("flashplay_send_touch", INPUT)
        result = check(30 <= i < 35, True, 0x17)
        if result:
            require(result == payload, "Touch report bypasses input subscription")
    return pair.results()


def test_heap(elf, app):
    windows = ((at("heap_end"), 4), (at("heap_minimum"), 4), (at("heap_available"), 4),
               (at("free_list"), 8), (CONTROLLER, CONTROLLER_SIZE))
    pair = KernelPair(elf, app, windows, Stacks)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.write(controller("interrupt_state"), "B", 1)
        cpu.write(controller("le_subscribed"), "B", 0)
    # Prime the real allocator before measuring the cost of a dropped report.
    address = pair.call("malloc", 16, result=True)
    pair.call("free", address)
    initial, = pair.factory.read(at("heap_available"), "I")
    for i in range(7):
        pair.call("flashplay_send_direct", budget=10000)
        available, = pair.factory.read(at("heap_available"), "I")
        count = min(i+1, 5)
        require(initial-available == 520*count, "Retained 512-byte buffer with allocator overhead")
        require(pair.factory.read(controller("le_outstanding"), "B") == (count,), "LE flow limit")
    return pair.results()
