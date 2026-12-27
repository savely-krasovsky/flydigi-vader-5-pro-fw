"""Check report formats and the application service that drives them."""

from itertools import product
from random import Random

from board import CONTROLLER
from diff_kernel import KernelPair
from machine import MEMCPY, RETURN


def compare_reports(elf, app):
    rng = Random(0x1E0890A)
    pair = KernelPair(elf, app, ((CONTROLLER, 6712),))
    def publish(*args):
        # The Xbox branch ends with a mask ROM copy into the send buffer.
        pair.factory.cpu.set_reg("rets", RETURN)
        return pair.factory.copy(*args)

    pair.factory.hook(MEMCPY, publish)
    for name, start, end in (("xbox_update", 0x1E0890A, 0x1E08D5C),
                             ("switch_update", 0x1E08976, 0x1E08A58)):
        pair.factory.hook(end, lambda *_: pair.factory.cpu.set_reg("rets", RETURN))
        for mask, hat, y in product((0, *(1 << i for i in range(18)), 0xffffffff),
                                    range(16), (0, 0x7fff, 0x8000, 0xffff)):
            initial = rng.randbytes(6712)
            lt, rt = rng.randrange(256), rng.randrange(256)
            for cpu in pair.both:
                cpu.store(CONTROLLER, initial)
                # Report construction uses the values held across hat conversion.
                # Alternate between the original RAM and a superseding sample.
                if y & 1:
                    cpu.write(CONTROLLER+11, "BBB", hat ^ 15, lt ^ 255, rt ^ 255)
                    cpu.write(CONTROLLER+288, "I", mask ^ 0x3ffff)
                else:
                    cpu.write(CONTROLLER+11, "BBB", hat, lt, rt)
                    cpu.write(CONTROLLER+288, "I", mask)
                cpu.write(CONTROLLER+652, "H", y)
                cpu.write(CONTROLLER+656, "H", y ^ 0xffff)
            # Loop state immediately after translating the directional pad.
            pair.factory.cpu.set_reg(9, CONTROLLER)
            pair.factory.cpu.set_reg(10, 0x1E14570)
            pair.factory.call(start, mask, hat, lt, rt)
            pair.rebuilt.call(name, mask, hat, lt, rt)
            pair.check(name)
    return pair.results()


def compare(elf, app):
    from struct import pack_into
    from board import BOARD
    from diff_endpoint import BUFFER, STATE
    from diff_hid import Hid, DMA
    from diff_track import MAPPING, RANDOM
    from diff_usb import UsbPair
    from machine import require
    from usb import WORK

    class Gamepad(Hid):
        def __init__(self, **kwargs):
            super().__init__(**kwargs)
            self.regs[0x1E5004] = 1 << 15
            self.hook(self.symbols.get("task_post", 0x259E), self.post)
            self.hook(RANDOM, self.adjust)
            self.hook(self.symbols.get("att_notify_input", 0x1E0F594), self.notify)
            self.hook(self.symbols.get("att_notify_touch", 0x1E0F62E), self.notify)

        hats = None
        observe = None

        def run(self, count):
            if self.hats is None and self.observe is None:
                return super().run(count)
            steps = super().run(1)
            if self.observe is not None and self.observe(self):
                self.observe = None
            if self.hats is None:
                return steps
            hat, = self.read(CONTROLLER+11, "B")
            if not self.hats or self.hats[-1] != hat:
                self.hats.append(hat)
            return steps

        def post(self, name, event, count, _):
            self.events.append(("post", self.load(name, 12), event, count))
            return 0

        def adjust(self, address, size, *_):
            self.store(address, b"\x81\x30"[:size])
            return 1

        def notify(self, data, size, *_):
            if size == 16:
                count, = self.read(data+15, "B")
                self.events.append(("touch", count, self.load(data, 5*count)))
            else:
                self.events.append(("input", self.load(data, size)))

    windows = ((CONTROLLER, 6712), (MAPPING, 900), (BOARD+96, 11), (0x6A00, 12), (0x2930, 1),
               (STATE, 512), (DMA, 68), (0x72D8, 2), (0x28000, 0x3f00))
    pair = UsbPair(elf, app, windows, Gamepad)
    for cpu in pair.both:
        cpu.start_stacks()
        cpu.write(CONTROLLER+384, "I", STATE)
    pair.call("usb_open_endpoint", 0x1E00C7E, 129, 3, 0, BUFFER)
    pair.call("usb_open_endpoint", 0x1E00C7E, 1, 3, 1, DMA)
    rng = Random(0x1E084B8)

    def service():
        for cpu in pair.both:
            cpu.packets.clear()
        pair.call("gamepad_service", 0x1E084B8, budget=180000)
        require(pair.factory.packets == pair.rebuilt.packets, "Gamepad USB reports")

    for mode, usb, wireless, warm, phase in product((0, 10, 11, 18, 19, 20), (0, 1),
                                                  (0, 1), (0, 31, 32), (0, 2, 3, 4)):
        data = bytearray(6712)
        data[14], data[92], data[120], data[121] = warm, mode, phase, 0x31
        data[91], data[99], data[224] = 1, 1, usb
        data[440], data[444] = wireless, wireless
        data[34:39] = bytes((144, 10, 90, 0, 255))
        data[614:650] = rng.randbytes(36)
        data[1248:1284] = b"\xff"*36
        data[3027:3033] = b"\xff"*6
        data[3636:3852] = (b"\0\0\xff\xff" + bytes(32)) * 6
        data[1436:1500] = rng.randbytes(64)
        pack_into("<I", data, 272, RANDOM)
        pack_into("<I", data, 328, (usb << 7) | (1 << 15) | (1 << 21))
        pack_into("<I", data, 384, STATE)
        pack_into("<I", data, 412, WORK)
        pack_into("<H", data, 138, 789)
        for cpu in pair.both:
            cpu.store(CONTROLLER, data)
            cpu.write(0x2930, "B", 0)
        for mask in (0, 1 << 27, 0x0fffffff, 0, rng.getrandbits(32)):
            sample = rng.randbytes(5) + mask.to_bytes(4, "little") + rng.randbytes(15)
            for cpu in pair.both:
                cpu.store(CONTROLLER+944, sample)
            service()
    for pressed, ticks in product((0, 1), (0, 1, 2, 9, 10, 399, 400, 10000, 10001, 65535)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+92, "B", 19)
            cpu.write(CONTROLLER+136, "H", ticks)
            cpu.write(CONTROLLER+328, "I", 0x800000)
            cpu.write(CONTROLLER+440, "B", 1)
            cpu.write(CONTROLLER+949, "I", pressed << 27)
        service()
    for cpu in pair.both:
        cpu.write(CONTROLLER+92, "B", 18)
        cpu.write(CONTROLLER, "BB", 1, 0)
        cpu.write(CONTROLLER+2732, "B", 0)
        cpu.write(CONTROLLER+320, "B", 1)
    service()

    # Main never sends the local profile gesture. Supply it at the sample
    # boundary to test the shared firmware path independently.
    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("gamepad_sample", 0x1E02E74),
                 lambda *_, cpu=cpu: cpu.write(CONTROLLER+288, "I", 1 << 19))
        cpu.write(CONTROLLER+14, "B", 32)
        cpu.write(CONTROLLER+92, "B", 11)
        cpu.write(CONTROLLER+444, "B", 1)
    for profile, latch, y in product((0, 96, 144, 184, 224), (0, 1),
                                     (0, 63, 64, 112, 113, 128, 143, 144, 192, 193, 255)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+34, "B", profile)
            cpu.write(CONTROLLER+316, "B", latch)
            cpu.write(CONTROLLER+320, "B", 0)
            cpu.write(CONTROLLER+946, "B", 255-y)
        service()

    # The shared byte exposes the four switches before the hat conversion.
    # Observe the intermediate value even for diagonals and opposite pairs.
    for switches in range(16):
        for cpu in pair.both:
            cpu.hook(cpu.symbols.get("gamepad_sample", 0x1E02E74),
                     lambda *_, cpu=cpu: cpu.write(CONTROLLER+288, "I", switches << 12))
            cpu.write(CONTROLLER+11, "B", 255)
            cpu.hats = []
        service()
        require(pair.factory.hats == pair.rebuilt.hats, f"D-pad transitions {switches:#x}")

    # The service carries the buttons and triggers sampled by change tracking
    # into both wireless report formats, even if the live inputs have moved.
    for mode, mask in product((18, 19), (0, 0x8004, 0x3ffff, 0x15421)):
        def next_sample(cpu):
            if cpu.read(CONTROLLER+11, "B") == (255,):
                return False
            cpu.write(CONTROLLER+288, "I", mask ^ 0x3ffff)
            cpu.write(CONTROLLER+12, "BB", 254, 1)
            return True

        for cpu in pair.both:
            cpu.hats = None
            cpu.hook(cpu.symbols.get("gamepad_sample", 0x1E02E74),
                     lambda *_, cpu=cpu: cpu.write(CONTROLLER+288, "I", mask))
            cpu.write(CONTROLLER+92, "B", mode)
            cpu.write(CONTROLLER+11, "BBB", 255, 33, 156)
            cpu.write(CONTROLLER+440, "B", 0)
            cpu.write(CONTROLLER+328, "I", 0)
            cpu.write(CONTROLLER, "B", 0)
            cpu.observe = next_sample
        service()
        require(all(cpu.observe is None for cpu in pair.both), "Sample replaced during hat conversion")
    return pair.results()
