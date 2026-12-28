"""Check report formats and the application service that drives them."""

from itertools import product
from random import Random

import pytest

from addresses import at, field, size
from board import CONTROLLER, controller
from board_io import WAKE_SAMPLES
from gamepad_profiles import FEEDBACK, feedback, play_profiles, set_feedback
from machine import MEMCPY, RETURN, Machine, require
from test_diff_endpoint import BUFFER, STATE
from test_diff_flashplay import DELAY
from test_diff_hid import DMA, Hid
from test_diff_kernel import KernelPair
from test_diff_track import MAPPING, RANDOM, TRACKS
from test_diff_usb import UsbPair
from usb import WORK

SERVICE = at("gamepad_service")
CONTROLLER_SIZE = size("Controller")
EMPTY_TRACKS = (b"\0\0\xff\xff" + bytes(32)) * 6


class ReportSampling(Machine):
    watch = None

    def run(self, count):
        if self.watch is None:
            return super().run(count)
        steps = super().run(1)
        if self.load(self.watch, 1) != b"\xa5":
            self.watch = None
            self.snapshot = (self.load(controller("switch_input"), 11),
                             self.load(controller("report_simple"), 12),
                             self.load(controller("report_work"), 16))
            self.write(controller("axes"), "4H", 0x5566, 0x6677, 0x7788, 0x8899)
        return steps


@pytest.mark.stage
def test_reports(elf, app):
    # The factory code has both functions within gamepad_service.
    stages = (("xbox_update", SERVICE + 1106, SERVICE + 2212),
              ("switch_update", SERVICE + 1214, SERVICE + 1440))
    rng = Random(stages[0][1])
    pair = KernelPair(elf, app, ((CONTROLLER, CONTROLLER_SIZE),), ReportSampling)

    def publish(*args):
        # The Xbox branch ends with a mask ROM copy into the send buffer.
        pair.factory.cpu.set_reg("rets", RETURN)
        return pair.factory.copy(*args)

    pair.factory.hook(MEMCPY, publish)
    for name, start, end in stages:
        pair.factory.hook(end, lambda *_: pair.factory.cpu.set_reg("rets", RETURN))
        for mask, hat, y in product((0, *(1 << i for i in range(18)), 0xffffffff),
                                    range(16), (0, 0x7fff, 0x8000, 0xffff)):
            initial = rng.randbytes(CONTROLLER_SIZE)
            lt, rt = rng.randrange(256), rng.randrange(256)
            for cpu in pair.both:
                cpu.store(CONTROLLER, initial)
                # Report construction uses the values held across hat conversion.
                # Alternate between the original RAM and a superseding sample.
                if y & 1:
                    cpu.write(controller("hat"), "BBB", hat ^ 15, lt ^ 255, rt ^ 255)
                    cpu.write(controller("buttons"), "I", mask ^ 0x3ffff)
                else:
                    cpu.write(controller("hat"), "BBB", hat, lt, rt)
                    cpu.write(controller("buttons"), "I", mask)
                cpu.write(controller("axes[1]"), "H", y)
                cpu.write(controller("axes[3]"), "H", y ^ 0xffff)
            # Loop state immediately after translating the directional pad.
            pair.factory.cpu.set_reg(9, CONTROLLER)
            pair.factory.cpu.set_reg(10, at("catalog"))
            pair.factory.call(start, mask, hat, lt, rt)
            pair.rebuilt.call(name, mask, hat, lt, rt)
            pair.check(name)

        # Change all four axes after each report byte in turn. The Switch
        # service builds its two formats from a single set of axis reads.
        xbox = name == "xbox_update"
        stores = ([controller("report_work")+i for i in range(16)] if xbox else
                  [controller("switch_input")+i for i in range(11)] +
                  [controller("report_simple")+i for i in range(1, 12)])
        for store in stores:
            for cpu in pair.both:
                cpu.store(CONTROLLER, bytes(CONTROLLER_SIZE))
                cpu.write(controller("axes"), "4H", 0x1111, 0x2222, 0x3333, 0x4444)
                for dest in stores:
                    cpu.write(dest, "B", 0xa5)
                cpu.watch = store
            pair.factory.cpu.set_reg(9, CONTROLLER)
            pair.factory.cpu.set_reg(10, at("catalog"))
            pair.factory.call(start, 0x4085, 3, 0x12, 0x23)
            pair.rebuilt.call(name, 0x4085, 3, 0x12, 0x23)
            require(all(cpu.watch is None for cpu in pair.both), f"{name} store at {store}")
            require(pair.factory.snapshot == pair.rebuilt.snapshot, f"{name} snapshot at {store}")
            pair.check(f"{name} axis sampling")
    return pair.results()


def test_gamepad(elf, app):
    # Thirteen saved words followed by 52 bytes of local storage.
    frame_size = 104
    touch_offset = 24
    scratch = bytes(range(0xb0, 0xc0))

    class Gamepad(Hid):
        # Include the notification delay, board and mapping in one window.
        mapping_end = MAPPING - 1 + 904
        ordered_windows = ((DELAY, mapping_end - DELAY),
                           *((address, 4) for address in FEEDBACK), (at("wireless_level"), 4),
                           (CONTROLLER, CONTROLLER_SIZE), (STATE, 512), (DMA, 68))

        def __init__(self, **kwargs):
            super().__init__(**kwargs)
            self.regs[0x1E5004] = 1 << 15
            self.hook("task_post", self.post)
            self.hook(RANDOM, self.adjust)
            self.hook("att_notify_input", self.notify)
            self.hook("att_notify_touch", self.notify)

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
            hat, = self.read(controller("hat"), "B")
            if not self.hats or self.hats[-1] != hat:
                self.hats.append(hat)
            return steps

        def post(self, name, event, count, _):
            self.events.append(("post", self.load(name, 12), event, count))
            return 0

        def adjust(self, address, length, *_):
            self.store(address, b"\x81\x30"[:length])
            return 1

        def copy(self, dst, src, length, unused):
            frame = self.call_stack - frame_size
            if src == self.at(controller("axes")) and length == 8:
                require(dst == frame + 16, "Wired stick snapshot")
                self.snapshots.add("sticks")
            if dst == self.at(controller("flashplay_input")) and length == 16:
                require(src == frame, "Flashplay input snapshot")
                self.snapshots.add("input")
            return super().copy(dst, src, length, unused)

        def notify(self, data, length, *_):
            if length == 16:
                count, = self.read(data+field("TouchReport.count"), "B")
                require(data == self.call_stack - frame_size + touch_offset,
                        "Touch report location")
                self.snapshots.add("touch")
                packet = self.load(data, length)
                self.events.append(("touch", count, packet))
            else:
                self.events.append(("input", self.load(data, length)))

    windows = ((CONTROLLER, CONTROLLER_SIZE), (MAPPING, size("mapping")),
               (at("board", "display_enabled"), 11), *((address, 4) for address in FEEDBACK),
               (DELAY, 1), (STATE, 512), (DMA, 68), (at("wireless_level"), 2), (0x28000, 0x3f00))
    pair = UsbPair(elf, app, windows, Gamepad)
    for cpu in pair.both:
        cpu.snapshots = set()
        cpu.start_stacks()
        cpu.write(controller("endpoints"), "I", STATE)
    pair.call("usb_open_endpoint", 129, 3, 0, BUFFER)
    pair.call("usb_open_endpoint", 1, 3, 1, DMA)
    rng = Random(0x1E084B8)

    def service():
        for cpu in pair.both:
            cpu.packets.clear()
        pair.call("gamepad_service", budget=180000)
        require(pair.factory.packets == pair.rebuilt.packets, "Gamepad USB reports")

    for mode, usb, wireless, warm, phase in product((0, 10, 11, 18, 19, 20), (0, 1),
                                                  (0, 1), (0, 31, 32), (0, 2, 3, 4)):
        addresses, output = rng.randbytes(36), rng.randbytes(64)
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(CONTROLLER_SIZE))
            cpu.write(controller("stick_warmup"), "B", warm)
            cpu.write(controller("mode"), "B", mode)
            cpu.write(controller("usb_phase"), "B", phase)
            cpu.write(controller("switch_mode"), "B", 0x31)
            cpu.write(controller("interrupt_state"), "B", 1)
            cpu.write(controller("peer_state"), "B", 1)
            cpu.write(controller("link_state"), "B", usb)
            cpu.write(controller("disconnect_pending"), "B", wireless)
            cpu.write(controller("hid_ready"), "B", wireless)
            cpu.write(controller("rumble.profile"), "5B", 144, 10, 90, 0, 255)
            # Six addresses in a row, from the test address to the local one.
            cpu.store(controller("test_address"), addresses)
            cpu.store(controller("chords"), b"\xff"*36)
            cpu.store(controller("mapping.priority"), b"\xff"*6)
            cpu.store(TRACKS, EMPTY_TRACKS)
            cpu.store(controller("hid_output"), output)
            cpu.write(controller("random_bytes"), "I", RANDOM)
            cpu.write(controller("flags"), "I", (usb << 7) | (1 << 15) | (1 << 21))
            cpu.write(controller("endpoints"), "I", STATE)
            cpu.write(controller("usb"), "I", WORK)
            cpu.write(controller("service_time"), "H", 789)
            cpu.write(DELAY, "B", 0)
        for mask in (0, 1 << 27, 0x0fffffff, 0, rng.getrandbits(32)):
            sample = rng.randbytes(5) + mask.to_bytes(4, "little") + rng.randbytes(15)
            for cpu in pair.both:
                cpu.store(controller("sample"), sample)
            service()
    for pressed, ticks in product((0, 1), (0, 1, 2, 9, 10, 399, 400, 10000, 10001, 65535)):
        for cpu in pair.both:
            cpu.write(controller("mode"), "B", 19)
            cpu.write(controller("home_ticks"), "H", ticks)
            cpu.write(controller("flags"), "I", 0x800000)
            cpu.write(controller("disconnect_pending"), "B", 1)
            cpu.write(controller("sample.buttons"), "I", pressed << 27)
        service()
    for cpu in pair.both:
        cpu.write(controller("mode"), "B", 18)
        cpu.write(controller("hid_ready_mask"), "BB", 1, 0)
        cpu.write(controller("hid_mailbox"), "B", 0)
        cpu.write(controller("gesture_changed"), "B", 1)
    service()

    # Main can replace the sample after either gyro read. Flashplay carries
    # the two latched words and the low nibble of the final battery reading.
    for level in (0x10, 0x5b, 0xff):
        def refresh(cpu):
            if cpu.cpu.pc == cpu.symbols["sample_gyro_y"]:
                cpu.write(controller("sample.gyro"), "hh", 222, -333)
            if cpu.cpu.pc != cpu.symbols["sample_battery"]:
                return False
            cpu.write(controller("sample.gyro"), "hh", 444, -555)
            cpu.write(controller("sample"), "B", level)
            return True

        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(CONTROLLER_SIZE))
            cpu.write(controller("interrupt_state"), "BB", 1, 20)
            cpu.write(controller("peer_state"), "B", 2)
            cpu.write(controller("sample"), "B", 7)
            cpu.write(controller("sample.gyro"), "hh", 111, -211)
            cpu.observe = refresh
        service()
        for cpu in pair.both:
            require(cpu.observe is None and
                    cpu.read(controller("flashplay_input.gyro_x"), "hhB") == (111, 333, level & 15),
                    "Gyro and battery sampling order")

    def prepare_flashplay(cpu):
        # Only the contacts in use and their count are initialized. Compare
        # the whole transmitted report, including unused contact slots.
        cpu.store(cpu.call_stack - frame_size + touch_offset, scratch)
        cpu.store(CONTROLLER, bytes(CONTROLLER_SIZE))
        cpu.write(controller("stick_warmup"), "B", 32)
        cpu.write(controller("interrupt_state"), "BB", 1, 20)
        cpu.write(controller("peer_state"), "B", 1)
        cpu.write(controller("random_bytes"), "I", RANDOM)
        cpu.write(controller("endpoints"), "I", STATE)
        cpu.write(controller("usb"), "I", WORK)
        cpu.write(controller("hid_ready"), "B", 1)
        cpu.store(controller("chords"), b"\xff"*36)
        cpu.store(controller("mapping.priority"), b"\xff"*6)
        cpu.store(TRACKS, EMPTY_TRACKS)
        cpu.store(MAPPING, b"\xff"*size("mapping"))
        set_feedback(cpu, 0, 0, 0)
        cpu.write(WAKE_SAMPLES, "B", 0)
        cpu.write(DELAY, "B", 0)

    # Convert every direction combination from Main through the Xbox report.
    for cpu in pair.both:
        prepare_flashplay(cpu)
        cpu.write(controller("mode"), "B", 19)
    hats = (15, 0, 2, 1, 4, 15, 3, 15, 6, 7, 15, 15, 5, 15, 15, 15)
    for mask, hat in enumerate(hats):
        for cpu in pair.both:
            cpu.write(controller("sample.buttons"), "I", mask)
        service()
        require(pair.factory.read(controller("hat"), "B") == (hat,), "Clockwise hat")
        require(pair.factory.read(controller("report_work.xbox.hat"), "B") == ((hat+1) & 15,),
                "Xbox hat")

    play_profiles(pair, prepare_flashplay, service)

    # Switching from touch to direct input releases each slot once. A
    # report holds three contacts. Any remaining releases wait one frame.
    for active in range(1, 7):
        for cpu in pair.both:
            prepare_flashplay(cpu)
            cpu.write(controller("mapping.output"), "B", 2)
            cpu.store(controller("previous_active"), b"\x01"*active)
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
            cpu.write(controller("mapping_mode"), "B", 1)
            cpu.write(controller("feedback_buttons"), "I", bit if before else other)
            cpu.store(controller("feedback"), b"\x01"+b"\xff"*15)
            cpu.write(controller("feedback.bindings"), "5B", source, mode, 90, 2, 0)
            cpu.write(controller("sample.buttons"), "I", buttons)
            set_feedback(cpu, 5, 32, 33)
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
            require(feedback(cpu) == expected and
                    cpu.load(at("board", "left"), 2) == bytes(expected[1:]) and
                    cpu.read(controller("feedback_buttons"), "I") == (buttons,),
                    f"Feedback index {source}, mode {mode}, {before} to {down}")

    # Exercise a real contact and its feedback binding in the same pass.
    # Press and hold for two samples, then release for two. Direct reports
    # bypass the contacts but still update the feedback binding.
    for direct, output, mode, motor, kind in product((0, 1), range(4), (0, 1), range(3),
                                                     (1, 7)):
        source = 0 if kind == 1 else 13
        for cpu in pair.both:
            prepare_flashplay(cpu)
            cpu.write(controller("mapping_mode"), "B", direct)
            cpu.store(controller("feedback"), b"\x01"+b"\xff"*15)
            cpu.write(controller("feedback.bindings"), "5B", source, mode, 90, 2, motor)
            cpu.write(controller("mapping.output"), "B", output)
            cpu.write(at("mapping", "axes"), "B8xB", 10, 13)
            cpu.write(at("mapping", "buttons"), "4B", source, kind, 65, 185)
        for frame, pressed in enumerate((1, 1, 0, 0)):
            for cpu in pair.both:
                cpu.store(controller("sample"), b"\x80"*4+bytes(20))
                cpu.write(controller("sample.buttons"), "I", pressed << source)
                if direct:
                    cpu.write(controller("sample.axes"), "B", (0, 127, 128, 255)[output])
            service()
            contact = (pressed if kind == 1 else not pressed) and not direct
            require(pair.factory.read(TRACKS, "B") == (int(contact),), "Mapped contact state")
            active = frame <= 2 if mode == 0 else pressed
            expected = bytes(90 if active and motor != other else 0 for other in (2, 1))
            require(pair.factory.load(at("board", "left"), 2) == expected,
                    "Feedback during mapped input")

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
            if cpu.cpu.pc == cpu.symbols["axis_curve"]:
                cpu.curve_sites.add(cpu.cpu.get_reg("rets"))
                sp = cpu.cpu.get_reg("sp")
                x, y, activity = cpu.cpu.r[:3]
                cpu.curves.append((cpu.call_stack-sp, x-sp, y-sp, cpu.read(x, "h")[0],
                                   cpu.read(y, "h")[0], activity))
                if mode == "virtual" and len(cpu.curves) == 1:
                    for member, value in zip(("filtered_x", "filtered_y", "activity"), virtual):
                        cpu.write(controller(f"mapping.{member}[2]"), "b", value)
            return False

        for cpu in pair.both:
            prepare_flashplay(cpu)
            cpu.store(controller("sample"), bytes((0, 208, 128, 128, 48))+bytes(19))
            cpu.write(controller("sample.buttons"), "I", mode != "toggle")
            for index in (0, 1, 2):
                cpu.write(at("mapping", f"axes[{index}]"), "5B", 11, 100, 110, 80, 80)
            if mode == "held":
                cpu.write(controller("tracks[0].source"), "BB", 0, 31)
                cpu.write(controller("tracks[0].scale_x"), "4b", 0, 0, 80, 80)
            elif mode != "sticks":
                cpu.write(controller("mapping.priority"), "B", 0)
                cpu.write(controller("mapping.toggle"), "B", mode == "toggle")
                kind = {"virtual": 34, "priority": 34, "bound": 11, "toggle": 15}[mode]
                cpu.write(at("mapping", "motion"), "8B", 0, kind, 9, 10, 0, 0, 80, 80)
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
            require(cpu.read(controller("mapping.motion_dx"), "hh") == delta,
                    f"{mode} motion result")

    for cpu in pair.both:
        require(len(cpu.curve_sites) == 7, "Distinct stick curve callers in the input loop")

    # Main never sends the local profile gesture. Supply it at the sample
    # boundary to test the shared firmware path independently.
    for cpu in pair.both:
        cpu.hook("gamepad_sample",
                 lambda *_, cpu=cpu: cpu.write(controller("buttons"), "I", 1 << 19))
        cpu.write(controller("stick_warmup"), "B", 32)
        cpu.write(controller("mode"), "B", 11)
        cpu.write(controller("hid_ready"), "B", 1)
    for profile, latch, y in product((0, 1, 96, 144, 184, 224, 255), (0, 1),
                                     (0, 63, 64, 112, 113, 128, 143, 144, 192, 193, 255)):
        for cpu in pair.both:
            cpu.write(controller("rumble.profile"), "B", profile)
            cpu.write(controller("gesture_latch"), "B", latch)
            cpu.write(controller("gesture_changed"), "B", 0)
            cpu.write(controller("sample.axes[1]"), "B", 255-y)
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
            require(cpu.read(controller("rumble.profile"), "B") == (level,) and
                    cpu.read(controller("gesture_latch"), "B") == (held,) and
                    cpu.read(controller("gesture_changed"), "B") == (level != profile,),
                    f"Local rumble gesture {profile}/{latch}/{y}")

    # Only the left timeout holds the override. It reaches zero at the
    # end of a tick, too late for that tick to release the latch.
    for left, right, override in product((0, 1), (0, 2), (0, 1, 0xfe, 0xff)):
        for cpu in pair.both:
            cpu.write(controller("sample.axes[1]"), "B", 127)
            cpu.write(controller("rumble.timeout"), "BB", left, right)
            cpu.write(controller("rumble_override"), "B", override)
        for tick in range(2):
            service()
            expected = 0 if tick >= left and override & 1 else override
            require(pair.factory.read(controller("rumble_override"), "B") == (expected,),
                    f"Override release {left}/{right}/{override} tick {tick}")

    # The shared byte exposes the four switches before the hat conversion.
    # Observe the intermediate value even for diagonals and opposite pairs.
    for switches in range(16):
        for cpu in pair.both:
            cpu.hook("gamepad_sample",
                     lambda *_, cpu=cpu: cpu.write(controller("buttons"), "I", switches << 12))
            cpu.write(controller("hat"), "B", 255)
            cpu.hats = []
        service()
        require(pair.factory.hats == pair.rebuilt.hats, f"D-pad transitions {switches:#x}")

    # The service carries the buttons and triggers sampled by change tracking
    # into both wireless report formats, even if the live inputs have moved.
    for mode, mask in product((18, 19), (0, 0x8004, 0x3ffff, 0x15421)):
        def next_sample(cpu):
            if cpu.read(controller("hat"), "B") == (255,):
                return False
            cpu.write(controller("buttons"), "I", mask ^ 0x3ffff)
            cpu.write(controller("lt"), "BB", 254, 1)
            return True

        for cpu in pair.both:
            cpu.hats = None
            cpu.hook("gamepad_sample",
                     lambda *_, cpu=cpu: cpu.write(controller("buttons"), "I", mask))
            cpu.write(controller("mode"), "B", mode)
            cpu.write(controller("hat"), "BBB", 255, 33, 156)
            cpu.write(controller("disconnect_pending"), "B", 0)
            cpu.write(controller("flags"), "I", 0)
            cpu.write(controller("hid_ready_mask"), "B", 0)
            cpu.observe = next_sample
        service()
        require(all(cpu.observe is None for cpu in pair.both),
                "Sample replaced during hat conversion")
    for cpu in pair.both:
        require(cpu.snapshots == {"sticks", "input", "touch"},
                "Gamepad stack buffers")
    return pair.results()
