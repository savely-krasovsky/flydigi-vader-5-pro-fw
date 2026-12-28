"""Check both channels, including the overlap of hold, timeout and quiet periods."""

import itertools
import random
from collections import Counter

import pytest

from addresses import at, field
from board import BOARD, CONTROLLER, INPUT, controller, packet
from machine import Machine, require
from rumble import Feedback, LATCHES, LEVELS, PROFILE, RUMBLE
from test_diff_kernel import KernelPair


# The two latches of the motors and the one of the override.
MOTORS = controller("motor")


class RumbleDecoder(Machine):
    ordered_windows = ((at("wireless_level"), 4), (INPUT, 4))


class MotorFeedback(Feedback):
    # A Switch packet feeds both decoders. The next tick can publish the
    # levels to Main, so observe both the controller and the SPI state.
    ordered_windows = ((BOARD, 120), (at("wireless_level"), 4), (CONTROLLER, 844), (INPUT, 20))

    def decode_band(self, address, *_):
        self.event("decode", address - self.at(CONTROLLER),
                   self.load(controller("rumble_level"), 1)[0])
        return next(self.activity)

    def update_motors(self, left, right, *_):
        self.event("update", left, right)
        return 0


class MotorObserver(Machine):
    """Record intermediate states visible to the other producer of motor requests."""

    def run(self, count):
        steps = super().run(1)
        state = (self.load(RUMBLE, 6), self.load(LEVELS, 2), self.load(MOTORS, 9))
        if not self.updates or state != self.updates[-1]:
            self.updates.append(state)
        return steps

    def capture(self, function, profile, *args):
        self.store(CONTROLLER, bytes(600))
        self.write(RUMBLE, "7B", 2, 3, 4, 5, 6, 7, profile)
        self.write(LEVELS, "2B", 32, 64)
        self.write(MOTORS, "B3xB3xB", 1, 0, 1)
        self.updates = []
        self.call(function, *args)
        return self.updates


class RangeObserver(Machine):
    """Interrupt publication of the two endpoints of a motor range."""

    def run(self, count):
        steps = super().run(1)
        minimum, maximum = self.read(self.range_address, "BB")
        if self.phase == 0 and minimum != 0xa5:
            require(maximum == 0x5a, "Publish motor minimum before maximum")
            # A profile change cannot redirect a range already in progress.
            self.write(PROFILE, "B", 0)
            self.phase = 1
        elif self.phase == 1 and maximum != 0x5a:
            # The request may have changed before either control is sampled.
            self.write(self.kick, "B", self.held)
            self.write(self.latch, "B", self.active)
            self.phase = 2
        return steps

    def capture(self, side, profile, held, active):
        self.store(CONTROLLER, bytes(600))
        self.range_address = controller(f"rumble.range[{side}]")
        self.kick = controller(f"rumble.kick[{side}]")
        self.latch = LATCHES[side]
        self.phase, self.held, self.active = 0, held, active
        self.write(PROFILE, "B", profile)
        self.write(self.range_address, "BB", 0xa5, 0x5a)
        self.write(self.kick, "B", int(not held))
        self.write(self.latch, "B", int(not active))
        level = self.call("rumble_level", side, 127)
        require(self.phase == 2, "Both range updates observed")
        return level, self.read(self.kick, "B")[0], self.read(self.range_address, "BB")


class TickObserver(Feedback):
    """Post a second request while the tick is publishing the current one."""

    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.output = self.symbols["motor_output"]

    def run(self, count):
        steps = super().run(1)
        if self.cpu.pc == self.output:
            self.outputs.append(tuple(self.cpu.r[:2]))
        if self.watch_kick and self.load(self.kick, 1) == b"\x01":
            self.write(self.quiet, "B", 9)
            self.watch_kick = False
        if self.watch_request and self.load(self.quiet, 1) == b"\x00":
            self.write(self.request, "B", 255)
            self.watch_request = False
        if self.watch_level and self.load(self.level, 1) != b"\xa1":
            self.write(LEVELS, "BB", 42, 57)
            self.watch_level = False
        return steps

    def capture(self, side, kick, timeout, request, quiet):
        self.store(CONTROLLER, bytes(600))
        self.kick = controller(f"rumble.kick[{side}]")
        self.request = controller(f"rumble.request[{side}]")
        self.quiet = controller(f"rumble.quiet[{side}]")
        self.level = controller(f"motors[{side}]")
        self.write(self.kick, "BxBxB", kick, timeout, request)
        self.write(self.quiet, "B", quiet)
        self.write(controller(f"rumble.range[{side}]"), "BB", 25, 128)
        self.write(LEVELS, "BB", 161, 161)
        self.watch_kick = kick == 2
        self.watch_request = request and kick < 2
        self.watch_level = not self.watch_kick
        self.outputs = []
        self.advance()
        require(not (self.watch_kick or self.watch_request or self.watch_level),
                "Expected motor tick replacement point")
        return self.outputs, self.load(self.quiet, 1)[0]


def test_requests(elf, app):
    factory, rebuilt = MotorObserver(app=app), MotorObserver(elf=elf)
    count = 0
    for profile in (0, 96, 184, 224):
        for left, right in itertools.product((0, 255), (0, 128)):
            args = ("rumble_update", profile, left, right)
            require(factory.capture(*args) == rebuilt.capture(*args), f"Motor update order {args}")
            count += 1
        for amplitude in (0, 195):
            args = ("rumble_override", profile, amplitude)
            require(factory.capture(*args) == rebuilt.capture(*args), f"Override order {args}")
            count += 1
    factory_range, rebuilt_range = RangeObserver(app=app), RangeObserver(elf=elf)
    # Each entry gives the profile, range and the two fixed kick levels.
    profiles = ((96, 25, 128, (178, 153)), (144, 25, 191, (204, 153)),
                (184, 51, 254, (204, 204)), (224, 76, 255, (255, 204)))
    ranges = 0
    for side, (profile, lo, hi, kick), held, active in itertools.product(
            (0, 1), profiles, (0, 0xff), (0, 0x80)):
        args = side, profile, held, active
        level = lo + 127 * (hi - lo) // 255 if active and not held else kick[side]
        remaining = held if held or active else (10, 5)[side]
        require(factory_range.capture(*args) == rebuilt_range.capture(*args) ==
                (level, remaining, (lo, hi)), f"Motor range sample {args}")
        ranges += 1
    return ({"motor request order": count, "motor ranges": ranges},
            factory.coverage() | factory_range.coverage())


@pytest.mark.stage
def test_tick_order(elf, app):
    original, candidate = TickObserver(app=app), TickObserver(elf=elf)
    ticks = 0
    for side in (0, 1):
        # A request arriving as the quiet counter clears is included on
        # kick expiry. A running motor already sampled its request.
        for kick, timeout, request, quiet, level in ((1, 0, 128, 2, 128), (0, 0, 128, 2, 76),
                                                     (0, 1, 0, 0, 0), (0, 0, 0, 3, 0)):
            args = side, kick, timeout, request, quiet
            # Only the opposite output comes from the replacement cache.
            expected = [(42, level) if side else (level, 57)]
            require(original.capture(*args) == candidate.capture(*args) ==
                    (expected, 3 if quiet == 3 else 0), f"Motor tick sample {args}")
            ticks += 1
        # The right channel clears its quiet count after decrementing
        # the kick counter. The left channel does so before decrementing.
        args = side, 2, 0, 128, 2
        require(original.capture(*args) == candidate.capture(*args) ==
                ([], 0 if side else 9), f"Motor kick order {side}")
        ticks += 1
    return {"motor tick order": ticks}, original.coverage()


def test_rumble(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 600),), MotorFeedback)
    for profile, side, held, active in itertools.product((0, 1, 96, 144, 184, 224, 255),
                                                         (0, 1, 2), (0, 1), (0, 1)):
        for amplitude in (0, 1, 100, 127, 128, 254, 255, 0xFFFFFFFF):
            for device in pair.both:
                device.write(PROFILE, "B", profile)
                device.write(controller(f"rumble.kick[{min(side, 1)}]"), "B", held)
                device.write(LATCHES[bool(side)], "B", active)
            pair.call("rumble_level", side, amplitude, result=True)

    return pair.results()


@pytest.mark.stage
def test_ticks(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 600),), MotorFeedback)
    rng = random.Random(0x1E051FC)

    def tick():
        for device in pair.both:
            device.advance()
        pair.check("rumble_tick")

    for _ in range(256):
        state = rng.randbytes(600)
        for device in pair.both:
            device.store(CONTROLLER, state)
        tick()

    for profile in (0, 96, 144, 184, 224, 255):
        for device in pair.both:
            device.store(CONTROLLER, bytes(600))
            device.write(PROFILE, "B", profile)
            device.write(controller("mode"), "B", 18)
        for left, right in ((0, 0), (128, 33), (0, 70), (45, 0), (255, 255), (0, 0)):
            pair.call("rumble_update", left, right, result=True)
            for _ in range(15):
                tick()
                a, b = [dev.transfer(packet(0x24)) for dev in pair.both]
                require(a == b, "Feedback over SPI")
                if pair.factory.ram_order is not None:
                    pair.factory.ram_order.check(pair.rebuilt.ram_order, "Feedback over SPI")
        pair.call("rumble_override", 184, result=True)
        for _ in range(106):
            tick()
        pair.call("rumble_override", 0, result=True)
    return pair.results()


def band_vectors(exhaustive=False):
    # Isolate the two pairs. With the other pair silent, sweep all 16
    # wire bits in extended runs, including the two frequency extension bits.
    if exhaustive:
        for word in range(65536):
            yield word.to_bytes(4, "little")
            if word:
                yield (word << 16).to_bytes(4, "little")
        return
    for frequency, level in itertools.product(range(0, 512, 4), (0, 2, 4, 24, 32, 34, 56, 88,
                                                                  140, 200, 202)):
        yield bytes((frequency & 255, level | (frequency >> 8), 0, 0))
    for frequency, level in itertools.product(range(128), (64, 65, 67, 74, 75, 78, 79, 82, 87,
                                                           90, 91, 96, 109, 110, 114, 115)):
        yield bytes((0, 0, frequency, level))


class BandObserver(Machine):
    """Keep the intervening history values visible between the two motors."""

    def run(self, count):
        steps = super().run(1)
        state = self.load(at("wireless_level"), 2), self.load(INPUT, 4)
        if not self.history or state != self.history[-1]:
            self.history.append(state)
        if self.replacement is not None:
            # A signed byte load can expose the sign-extended frequency first.
            ready = (self.markers.intersection(self.cpu.r) if self.markers
                     else self.level in state[0])
            if ready:
                self.store(INPUT + 4 - len(self.replacement), self.replacement)
                self.replacement = None
        return steps

    def decode(self, name, band, replacement=None, *, after_byte=None):
        self.markers = set()
        if after_byte is not None:
            value = band[after_byte]
            self.markers.add(value)
            if value & 0x80:
                self.markers.add(value | 0xffffff00)
            require(self.markers.isdisjoint(self.cpu.r), "Unambiguous rumble sample")
        self.level = band[3]
        self.replacement = replacement
        self.store(at("wireless_level"), bytes((43, 61)))
        self.store(INPUT, band)
        self.history = []
        active = self.call(name, INPUT)
        require(self.replacement is None, "Expected band replacement point")
        return active, self.history


def test_bands(elf, app, exhaustive=False):
    pair = KernelPair(elf, app, ((at("wireless_level"), 2), (INPUT, 4)), RumbleDecoder)
    counts = Counter()
    original, candidate = BandObserver(app=app), BandObserver(elf=elf)
    rng = random.Random(0x1E05464)
    special = [bytes(data) for data in ((3, 24, 0, 0), (26, 24, 0, 0), (194, 3, 0, 0),
                                        (194, 0, 15, 0), (194, 0, 14, 0), (0, 0, 128, 96))]
    for name in ("switch_rumble_wireless", "switch_rumble_usb"):
        # Compare each change, including the biased and expanded levels,
        # the two fixed presets and the rewrite of the high-band pair.
        for data in [(0, 0, 3, 75), (0, 0, 1, 65), (0, 0, 95, 96), (0, 0, 71, 87),
                     (0, 0, 64, 82), (0, 0, 3, 114), (0, 0, 90, 87), (0, 0, 23, 90),
                     (0, 0, 23, 91), (0, 0, 27, 91), (0, 0, 75, 87), (0, 0, 23, 87),
                     (0, 0, 64, 114), (0, 0, 192, 114), (0, 0, 218, 87), (0, 0, 51, 114),
                     (128, 140, 51, 114), (128, 141, 51, 114), (240, 2, 51, 114),
                     (0, 3, 51, 114), (120, 88, 64, 82), (120, 89, 64, 82),
                     (28, 75, 71, 87), (3, 24, 0, 0), (194, 0, 15, 0)]:
            require(original.decode(name, bytes(data)) == candidate.decode(name, bytes(data)),
                    f"{name} history order {data}")
            counts["band history order"] += 1
        # Both transports sample the high pair in wire order, even for
        # an unsupported frequency. The next report can then supply the
        # low-band preset.
        for frequency in (3, 26, 194):
            band = bytes((frequency, 0, 64, 82))
            replacement = bytes((0, 3 if frequency == 194 else 24, 51, 114))
            expected = original.decode(name, band, replacement, after_byte=0)
            actual = candidate.decode(name, band, replacement, after_byte=0)
            require(expected == actual, f"{name} high frequency before amplitude {band.hex()}")
            counts["band frequency sample"] += 1
        for frequency in (1, 5, 127, 255):
            band = bytes((frequency, 173, 64, 82))
            replacement = bytes((3, 24, 51, 114))
            expected = original.decode(name, band, replacement, after_byte=1)
            actual = candidate.decode(name, band, replacement, after_byte=1)
            require(expected == actual, f"{name} complete high-band sample {band.hex()}")
            counts["band amplitude sample"] += 1
        # A request arriving between the two low-band reads changes only
        # the amplitude used for this motor.
        for frequency, level, next_level in ((64, 82, 114), (51, 114, 65), (192, 82, 65)):
            band = bytes((0, 0, frequency, level))
            replacement = bytes((0, next_level))
            expected = original.decode(name, band, replacement, after_byte=2)
            actual = candidate.decode(name, band, replacement, after_byte=2)
            require(expected == actual, f"{name} low frequency before amplitude {band.hex()}")
            counts["band frequency sample"] += 1
        # Replace the low band when its raw amplitude reaches the history
        # byte. Preset selection still uses the earlier frequency, including
        # its high bit. The active high band can suppress normal expansion.
        for high, (frequency, level, next_frequency) in itertools.product(
                ((0, 0), (100, 8)), ((64, 82, 0), (0, 82, 64), (51, 114, 0),
                                     (3, 114, 0), (7, 114, 64), (192, 82, 64))):
            band = bytes((*high, frequency, level))
            replacement = bytes((next_frequency, 0))
            expected = original.decode(name, band, replacement)
            require(expected == candidate.decode(name, band, replacement),
                    f"{name} sampled low band {band.hex()} -> {replacement.hex()}")
            counts["band replacement"] += 1
        for band in itertools.chain(special, band_vectors(exhaustive), (rng.randbytes(4)
                                                                       for _ in range(256))):
            history = rng.randbytes(2)
            for device in pair.both:
                device.store(at("wireless_level"), history)
                device.store(INPUT, band)
            try:
                active = pair.call(name, INPUT, result=True)
                require(active in (0, 1), f"Unexpected decoder result {active}")
            except AssertionError as error:
                raise AssertionError(f"{name} {band.hex()} history {history.hex()}") from error
    # Wireless silence presets match the wire bytes. Bit zero extends
    # the high frequency, so the next odd byte no longer mutes the band.
    # Active high suppresses ordinary low expansion but not fixed presets.
    muted = ((120, 24), (124, 24), (124, 56), (128, 56), (128, 140))
    for (frequency, amplitude), extension in itertools.product(muted, (0, 1)):
        high = (frequency, amplitude | extension)
        for low, expected, last in (((0, 96), extension, 96 if extension else 0),
                                    ((0, 75), 1, 75 if extension else 22),
                                    ((3, 114), 1, 100)):
            for device in pair.both:
                device.store(INPUT, bytes(high + low))
                device.write(at("wireless_level"), "B", 0xAB)
            active = pair.call("switch_rumble_wireless", INPUT, result=True)
            require(active == expected and pair.factory.read(at("wireless_level"), "B") == (last,),
                    f"Wireless high {high} and low {low}")
    sweeps, visited = pair.results()
    counts.update(sweeps)
    return counts, visited


class PacketObserver(Machine):
    """Capture the writes visible while an incoming vibration request is copied."""

    def run(self, count):
        steps = super().run(1)
        request = self.load(controller("switch_rumble"), 10)
        if not self.frames or request != self.frames[-1]:
            self.frames.append(request)
            if self.flip and len(self.frames) == 2:
                self.write(controller("switch_usb"), "B", 1 - self.usb)
        return steps

    def receive(self, usb, request, flip):
        self.usb, self.flip = usb, flip
        self.store(CONTROLLER, bytes(844))
        self.write(controller("switch_usb"), "B", usb)
        self.write(controller("rumble_override"), "B", 1)
        self.store(INPUT, (b"" if usb else b"?" * 9) + request)
        self.frames = []
        self.call("switch_rumble_receive", INPUT)
        return self.frames


def test_packets(elf, app):
    factory, rebuilt = PacketObserver(app=app), PacketObserver(elf=elf)
    request = bytes(range(1, 11))
    expected = [request[:i] + bytes(10 - i) for i in range(11)]
    for usb, flip in itertools.product((0, 1), repeat=2):
        require(factory.receive(usb, request, flip) == expected, "Factory vibration copy order")
        require(rebuilt.receive(usb, request, flip) == expected, "Switch vibration byte order")

    pair = KernelPair(elf, app, ((CONTROLLER, 844), (at("wireless_level"), 2), (INPUT, 20)),
                      MotorFeedback)
    rng = random.Random(0x1E0574C)
    for usb, override, profile, timeout, kick, flags in itertools.product(
            (0, 1), (0, 1), (0, 96, 144, 184, 224, 7), (0, 1, 4, 5, 20), (0, 1), range(4)):
        initial = rng.randbytes(844)
        data = (rng.randbytes(2) + (bytes((128, 100, 0, 0)) if flags & 1 else bytes(4)) +
                (bytes((194, 0, 15, 0)) if flags & 2 else bytes(4)))
        for device in pair.both:
            device.store(CONTROLLER, initial)
            device.write(controller("switch_usb"), "B", usb)
            device.write(MOTORS, "B3xB3xB", flags & 1, flags >> 1, override)
            device.write(RUMBLE, "4B2xB", kick, kick, timeout, timeout, profile)
            device.store(INPUT, (b"" if usb else bytes(9)) + data)
        pair.call("switch_rumble_receive", INPUT)

    # The decoder itself returns zero or one. Inject other byte values to
    # distinguish the caller's intermediate store from its final on/off mix.
    for device in pair.both:
        device.hook("switch_rumble_wireless", device.decode_band)
        device.hook("rumble_update", device.update_motors)
    bands = [field(f"Controller.switch_rumble.motor[{side}]") for side in (0, 1)]
    for left, right in itertools.product((0, 1, 2, 0x80, 0xFF), repeat=2):
        for device in pair.both:
            device.store(CONTROLLER, bytes(844))
            device.write(controller("rumble_level"), "B", 0xAB)
            device.activity = iter((left, right))
        pair.call("switch_rumble_apply")
        for device in pair.both:
            require(device.events == [("decode", bands[0], 0), ("decode", bands[1], left),
                                      ("update", 255 if left else 0, 255 if right else 0)],
                    f"Wireless decoder byte results {left}/{right}")
    return pair.results()
