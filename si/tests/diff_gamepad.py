"""Check report formats and the application service that drives them."""

from itertools import product
from random import Random

from board import CONTROLLER
from diff_kernel import KernelPair
from machine import MEMCPY, RETURN, Machine, require


class ReportSampling(Machine):
    watch = None

    def run(self, count):
        if self.watch is None:
            return super().run(count)
        steps = super().run(1)
        if self.load(self.watch, 1) != b"\xa5":
            self.watch = None
            self.snapshot = (self.load(CONTROLLER+789, 11), self.load(CONTROLLER+1564, 12),
                             self.load(CONTROLLER+1692, 16))
            self.write(CONTROLLER+650, "4H", 0x5566, 0x6677, 0x7788, 0x8899)
        return steps


def compare_reports(elf, app):
    rng = Random(0x1E0890A)
    pair = KernelPair(elf, app, ((CONTROLLER, 6712),), ReportSampling)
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

        # Change all four axes after each report byte in turn. The Switch
        # service builds its two formats from a single set of axis reads.
        xbox = name == "xbox_update"
        stores = range(1692, 1708) if xbox else (*range(789, 800), *range(1565, 1576))
        for offset in stores:
            for cpu in pair.both:
                cpu.store(CONTROLLER, bytes(6712))
                cpu.write(CONTROLLER+650, "4H", 0x1111, 0x2222, 0x3333, 0x4444)
                for dest in stores:
                    cpu.write(CONTROLLER+dest, "B", 0xa5)
                cpu.watch = CONTROLLER+offset
            pair.factory.cpu.set_reg(9, CONTROLLER)
            pair.factory.cpu.set_reg(10, 0x1E14570)
            pair.factory.call(start, 0x4085, 3, 0x12, 0x23)
            pair.rebuilt.call(name, 0x4085, 3, 0x12, 0x23)
            require(all(cpu.watch is None for cpu in pair.both), f"{name} store at {offset}")
            require(pair.factory.snapshot == pair.rebuilt.snapshot, f"{name} snapshot at {offset}")
            pair.check(f"{name} axis sampling")
    return pair.results()


def compare(elf, app):
    from struct import pack_into
    from board import BOARD
    from diff_endpoint import BUFFER, STATE
    from diff_flashplay import DELAY
    from diff_hid import Hid, DMA
    from diff_track import BUTTONS, MAPPING, MOTION, RANDOM, STATE as MAPPING_STATE, TRACKS
    from diff_usb import UsbPair
    from gamepad_profiles import play_profiles
    from usb import WORK

    # Thirteen saved words followed by 52 bytes of local storage.
    frame_size = 104
    touch_offset = 24
    scratch = bytes(range(0xb0, 0xc0))

    class Gamepad(Hid):
        # Include the notification delay, board and mapping in one window.
        mapping_end = MAPPING - 1 + 904
        ordered_windows = ((DELAY, mapping_end - DELAY), (0x6A00, 12), (0x72D8, 4),
                           (CONTROLLER, 6712), (STATE, 512), (DMA, 68))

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

        def copy(self, dst, src, size, unused):
            frame = self.call_stack - frame_size
            if src == CONTROLLER + 650 and size == 8:
                require(dst == frame + 16, "Wired stick snapshot")
                self.snapshots.add("sticks")
            if dst == CONTROLLER + 708 and size == 16:
                require(src == frame, "Flashplay input snapshot")
                self.snapshots.add("input")
            return super().copy(dst, src, size, unused)

        def notify(self, data, size, *_):
            if size == 16:
                count, = self.read(data+15, "B")
                require(data == self.call_stack - frame_size + touch_offset, "Touch report location")
                self.snapshots.add("touch")
                packet = self.load(data, size)
                self.events.append(("touch", count, packet))
            else:
                self.events.append(("input", self.load(data, size)))

    windows = ((CONTROLLER, 6712), (MAPPING, 900), (BOARD+96, 11), (0x6A00, 12), (DELAY, 1),
               (STATE, 512), (DMA, 68), (0x72D8, 2), (0x28000, 0x3f00))
    pair = UsbPair(elf, app, windows, Gamepad)
    for cpu in pair.both:
        cpu.snapshots = set()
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

    # Main can replace the sample after either gyro read. Flashplay carries
    # the two latched words and the low nibble of the final battery reading.
    for level in (0x10, 0x5b, 0xff):
        def refresh(cpu):
            if cpu.cpu.pc == cpu.symbols.get("sample_gyro_y", 0x1E047A8):
                cpu.write(CONTROLLER+954, "hh", 222, -333)
            if cpu.cpu.pc != cpu.symbols.get("sample_battery", 0x1E0472C):
                return False
            cpu.write(CONTROLLER+954, "hh", 444, -555)
            cpu.write(CONTROLLER+944, "B", level)
            return True

        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6712))
            cpu.write(CONTROLLER+91, "BB", 1, 20)
            cpu.write(CONTROLLER+99, "B", 2)
            cpu.write(CONTROLLER+944, "B", 7)
            cpu.write(CONTROLLER+954, "hh", 111, -211)
            cpu.observe = refresh
        service()
        for cpu in pair.both:
            require(cpu.observe is None and cpu.read(CONTROLLER+718, "hhB") == (111, 333, level & 15),
                    "Gyro and battery sampling order")

    def prepare_flashplay(cpu):
        # Only the contacts in use and their count are initialized. Compare
        # the whole transmitted report, including unused contact slots.
        cpu.store(cpu.call_stack - frame_size + touch_offset, scratch)
        cpu.store(CONTROLLER, bytes(6712))
        cpu.write(CONTROLLER+14, "B", 32)
        cpu.write(CONTROLLER+91, "BB", 1, 20)
        cpu.write(CONTROLLER+99, "B", 1)
        cpu.write(CONTROLLER+272, "I", RANDOM)
        cpu.write(CONTROLLER+384, "I", STATE)
        cpu.write(CONTROLLER+412, "I", WORK)
        cpu.write(CONTROLLER+444, "B", 1)
        cpu.store(CONTROLLER+1248, b"\xff"*36)
        cpu.store(CONTROLLER+3027, b"\xff"*6)
        cpu.store(TRACKS, (b"\0\0\xff\xff" + bytes(32))*6)
        cpu.store(MAPPING, b"\xff"*900)
        cpu.store(0x6A00, bytes(12))
        cpu.write(DELAY, "B", 0)

    # Convert every direction combination from Main through the Xbox report.
    for cpu in pair.both:
        prepare_flashplay(cpu)
        cpu.write(CONTROLLER+92, "B", 19)
    hats = (15, 0, 2, 1, 4, 15, 3, 15, 6, 7, 15, 15, 5, 15, 15, 15)
    for mask, hat in enumerate(hats):
        for cpu in pair.both:
            cpu.write(CONTROLLER+949, "I", mask)
        service()
        require(pair.factory.read(CONTROLLER+11, "B") == (hat,), "Clockwise hat")
        require(pair.factory.read(CONTROLLER+1692+13, "B") == ((hat+1) & 15,), "Xbox hat")

    play_profiles(pair, prepare_flashplay, service)

    # Switching from touch to direct input releases each slot once. A
    # report holds three contacts. Any remaining releases wait one frame.
    for active in range(1, 7):
        for cpu in pair.both:
            prepare_flashplay(cpu)
            cpu.write(MAPPING_STATE+38, "B", 2)
            cpu.store(CONTROLLER+572, b"\x01"*active)
        for first in range(0, active, 3):
            service()
            count = min(active-first, 3)
            for cpu in pair.both:
                reports = [item[2] for item in cpu.events if item[0] == "touch"]
                require(len(reports) == 1 and reports[0][15] == count, "Touch release count")
                ids = bytes(slot << 2 for slot in range(first, first+count))
                require(reports[0][:5*count:5] == ids, "Touch release order")
                if first == 0:
                    require(reports[0][5*count:15] == scratch[5*count:15], "Untouched slots")

    # A press tests a bit modulo 32. Holding a key shifts a 32-bit word
    # and drops the bit entirely above 31. Check all four transitions.
    # When the selected bit is clear, every other bit is set. Seed a running
    # timer to distinguish unbound, decremented, reloaded and cleared states.
    for source, mode, before, down in product(range(256), (0, 1), (0, 1), (0, 1)):
        bit = 1 << (source % 32)
        other = 0xffffffff ^ bit
        buttons = bit if down else other
        for cpu in pair.both:
            prepare_flashplay(cpu)
            cpu.write(CONTROLLER+131, "B", 1)
            cpu.write(CONTROLLER+252, "I", bit if before else other)
            cpu.store(CONTROLLER+724, b"\x01"+b"\xff"*15)
            cpu.write(CONTROLLER+725, "5B", source, mode, 90, 2, 0)
            cpu.write(CONTROLLER+949, "I", buttons)
            cpu.write(0x6A00, "B3xB3xB", 5, 32, 33)
        service()
        expected = (5, 32, 33)
        if source != 255 and mode == 0:
            expected = (2, 90, 90) if down and not before else (4, 32, 33)
        elif source < 32:
            if down:
                expected = (2, 90, 90)
            elif before:
                expected = (0, 0, 0)
        for cpu in pair.both:
            require(cpu.read(0x6A00, "B3xB3xB") == expected and
                    cpu.load(BOARD+105, 2) == bytes(expected[1:]) and
                    cpu.read(CONTROLLER+252, "I") == (buttons,),
                    f"Feedback index {source}, mode {mode}, {before} to {down}")

    # Exercise a real contact and its feedback binding in the same pass.
    # Press and hold for two samples, then release for two. Direct reports
    # bypass the contacts but still update the feedback binding.
    for direct, output, mode, motor, kind in product((0, 1), range(4), (0, 1), range(3), (1, 7)):
        source = 0 if kind == 1 else 13
        for cpu in pair.both:
            prepare_flashplay(cpu)
            cpu.write(CONTROLLER+131, "B", direct)
            cpu.store(CONTROLLER+724, b"\x01"+b"\xff"*15)
            cpu.write(CONTROLLER+725, "5B", source, mode, 90, 2, motor)
            cpu.write(CONTROLLER+3026, "B", output)
            cpu.write(MAPPING+16, "B8xB", 10, 13)
            cpu.write(BUTTONS, "4B", source, kind, 65, 185)
        for frame, pressed in enumerate((1, 1, 0, 0)):
            for cpu in pair.both:
                cpu.store(CONTROLLER+944, b"\x80"*4+bytes(20))
                cpu.write(CONTROLLER+949, "I", pressed << source)
                if direct:
                    cpu.write(CONTROLLER+945, "B", (0, 127, 128, 255)[output])
            service()
            contact = (pressed if kind == 1 else not pressed) and not direct
            require(pair.factory.read(TRACKS, "B") == (int(contact),), "Mapped contact state")
            active = frame <= 2 if mode == 0 else pressed
            expected = bytes((90 if active and motor != 2 else 0, 90 if active and motor != 1 else 0))
            require(pair.factory.load(BOARD+105, 2) == expected, "Feedback during mapped input")

    # All seven curve sites share the same two coordinates. On a
    # priority binding the virtual stick can become active while the
    # right stick is being processed, replacing that result in place.
    left = (77, 0, 77)
    right = (0, -77, 77)
    virtual = (-77, 0, 77)
    for cpu in pair.both:
        cpu.curve_sites = set()
    for mode in ("sticks", "priority", "virtual", "bound", "toggle", "held"):
        def trace(cpu):
            if cpu.cpu.pc == cpu.symbols.get("axis_curve", 0x1E07C70):
                cpu.curve_sites.add(cpu.cpu.get_reg("rets"))
                sp = cpu.cpu.get_reg("sp")
                x, y, activity = cpu.cpu.r[:3]
                cpu.curves.append((cpu.call_stack-sp, x-sp, y-sp, cpu.read(x, "h")[0],
                                   cpu.read(y, "h")[0], activity))
                if mode == "virtual" and len(cpu.curves) == 1:
                    for offset, value in zip((15, 18, 21), virtual):
                        cpu.write(MAPPING_STATE+offset, "b", value)
            return False

        for cpu in pair.both:
            prepare_flashplay(cpu)
            cpu.store(CONTROLLER+944, bytes((0, 208, 128, 128, 48))+bytes(19))
            cpu.write(CONTROLLER+949, "I", mode != "toggle")
            for index in (0, 1, 2):
                cpu.write(MAPPING+16+index*9, "5B", 11, 100, 110, 80, 80)
            if mode == "held":
                cpu.write(TRACKS+2, "BB", 0, 31)
                cpu.write(TRACKS+12, "4b", 0, 0, 80, 80)
            elif mode != "sticks":
                cpu.write(MAPPING_STATE+39, "B", 0)
                cpu.write(MAPPING_STATE+45, "B", mode == "toggle")
                kind = {"virtual": 34, "priority": 34, "bound": 11, "toggle": 15}[mode]
                cpu.write(MOTION, "8B", 0, kind, 9, 10, 0, 0, 80, 80)
            cpu.curves = []
            cpu.observe = trace
        service()
        for cpu in pair.both:
            cpu.observe = None
            inputs = {"sticks": [left, right], "virtual": [right, virtual]}.get(mode, [right])
            # Thirteen saved registers and 52 bytes of local storage.
            expected = [(104, 46, 44, *sample) for sample in inputs]
            require(cpu.curves == expected, f"{mode} curve arguments and frame")
            delta = {"priority": (80, 29), "virtual": (29, 80)}.get(mode, (0, -51))
            require(cpu.read(MAPPING_STATE+34, "hh") == delta, f"{mode} motion result")

    for cpu in pair.both:
        require(len(cpu.curve_sites) == 7, "Distinct stick curve callers in the input loop")

    # Main never sends the local profile gesture. Supply it at the sample
    # boundary to test the shared firmware path independently.
    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("gamepad_sample", 0x1E02E74),
                 lambda *_, cpu=cpu: cpu.write(CONTROLLER+288, "I", 1 << 19))
        cpu.write(CONTROLLER+14, "B", 32)
        cpu.write(CONTROLLER+92, "B", 11)
        cpu.write(CONTROLLER+444, "B", 1)
    for profile, latch, y in product((0, 1, 96, 144, 184, 224, 255), (0, 1),
                                     (0, 63, 64, 112, 113, 128, 143, 144, 192, 193, 255)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+34, "B", profile)
            cpu.write(CONTROLLER+316, "B", latch)
            cpu.write(CONTROLLER+320, "B", 0)
            cpu.write(CONTROLLER+946, "B", 255-y)
        service()
        if latch:
            level, held = profile, not 113 <= y <= 143
        elif y < 64:
            level, held = {0: 0, 96: 0, 144: 96, 184: 144}.get(profile, 184), True
        elif y > 192:
            level, held = {0: 96, 96: 144}.get(profile, 184), True
        else:
            level, held = profile, False
        for cpu in pair.both:
            require(cpu.read(CONTROLLER+34, "B") == (level,) and
                    cpu.read(CONTROLLER+316, "B") == (held,) and
                    cpu.read(CONTROLLER+320, "B") == (level != profile,),
                    f"Local rumble gesture {profile}/{latch}/{y}")

    # Only the left timeout holds the override. It reaches zero at the
    # end of a tick, too late for that tick to release the latch.
    for left, right, override in product((0, 1), (0, 2), (0, 1, 0xfe, 0xff)):
        for cpu in pair.both:
            cpu.write(CONTROLLER+946, "B", 127)
            cpu.write(CONTROLLER+30, "BB", left, right)
            cpu.write(CONTROLLER+312, "B", override)
        for tick in range(2):
            service()
            expected = 0 if tick >= left and override & 1 else override
            require(pair.factory.read(CONTROLLER+312, "B") == (expected,),
                    f"Override release {left}/{right}/{override} tick {tick}")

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
    for cpu in pair.both:
        require(cpu.snapshots == {"sticks", "input", "touch"},
                "Gamepad stack buffers")
    return pair.results()
