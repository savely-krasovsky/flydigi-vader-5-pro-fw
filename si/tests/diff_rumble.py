"""Check both channels, including the overlap of hold, timeout and quiet periods."""

import itertools
import random

from board import CONTROLLER, INPUT, packet
from diff_kernel import KernelPair
from machine import Machine, require
from rumble import Feedback, LATCHES, LEVELS, PROFILE, RUMBLE


class MotorObserver(Machine):
    """Record intermediate states visible to the other producer of motor requests."""

    def run(self, count):
        steps = super().run(1)
        state = (self.load(RUMBLE, 6), self.load(LEVELS, 2), self.load(LATCHES, 9))
        if not self.updates or state != self.updates[-1]:
            self.updates.append(state)
        return steps

    def capture(self, function, address, profile, *args):
        self.store(CONTROLLER, bytes(600))
        self.write(RUMBLE, "7B", 2, 3, 4, 5, 6, 7, profile)
        self.write(LEVELS, "2B", 32, 64)
        self.write(LATCHES, "B3xB3xB", 1, 0, 1)
        self.updates = []
        self.call(self.symbols.get(function, address), *args)
        return self.updates


def compare_requests(elf, app):
    factory, rebuilt = MotorObserver(app=app), MotorObserver(elf=elf)
    count = 0
    for profile in (0, 96, 184, 224):
        for left, right in itertools.product((0, 255), (0, 128)):
            args = ("rumble_update", 0x1E0535C, profile, left, right)
            require(factory.capture(*args) == rebuilt.capture(*args), f"Motor update order {args}")
            count += 1
        for amplitude in (0, 195):
            args = ("rumble_override", 0x1E0540E, profile, amplitude)
            require(factory.capture(*args) == rebuilt.capture(*args), f"Override order {args}")
            count += 1
    return {"motor request order": count}, factory.coverage()


def compare(elf, app):
    pair = KernelPair(elf, app, ((CONTROLLER, 600),), Feedback)
    rng = random.Random(0x1E051FC)
    for profile, side, held, active in itertools.product((0, 1, 96, 144, 184, 224, 255),
                                                         (0, 1, 2), (0, 1), (0, 1)):
        for amplitude in (0, 1, 100, 127, 128, 254, 255, 0xFFFFFFFF):
            for device in pair.both:
                device.write(PROFILE, "B", profile)
                device.write(RUMBLE + bool(side), "B", held)
                device.write(LATCHES + 4 * bool(side), "B", active)
            pair.call("rumble_level", 0x1E051FC, side, amplitude, result=True)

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
            device.write(CONTROLLER + 92, "B", 18)
        for left, right in ((0, 0), (128, 33), (0, 70), (45, 0), (255, 255), (0, 0)):
            pair.call("rumble_update", 0x1E0535C, left, right, result=True)
            for _ in range(15):
                tick()
                a, b = [dev.transfer(packet(0x24)) for dev in pair.both]
                require(a == b, "Feedback over SPI")
        pair.call("rumble_override", 0x1E0540E, 184, result=True)
        for _ in range(106):
            tick()
        pair.call("rumble_override", 0x1E0540E, 0, result=True)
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
        state = self.load(0x72D8, 2), self.load(INPUT, 4)
        if not self.history or state != self.history[-1]:
            self.history.append(state)
        if self.replacement is not None:
            # A signed byte load can expose the sign-extended frequency first.
            ready = (self.markers.intersection(self.cpu.r) if self.markers
                     else self.level in state[0])
            if ready:
                self.store(INPUT + 2, self.replacement)
                self.replacement = None
        return steps

    def decode(self, address, band, replacement=None, *, after_frequency=False):
        self.markers = set()
        if after_frequency:
            self.markers.add(band[2])
            if band[2] & 0x80:
                self.markers.add(band[2] | 0xffffff00)
            require(self.markers.isdisjoint(self.cpu.r), "Unambiguous frequency marker")
        self.level = band[3]
        self.replacement = replacement
        self.store(0x72D8, bytes((43, 61)))
        self.store(INPUT, band)
        self.history = []
        active = self.call(address, INPUT)
        require(self.replacement is None, "Expected band replacement point")
        return active, self.history


def compare_bands(elf, app, exhaustive=False):
    from collections import Counter

    a, b = Machine(app=app), Machine(elf=elf)
    counts = Counter()
    original, candidate = BandObserver(app=app), BandObserver(elf=elf)
    rng = random.Random(0x1E05464)
    special = [bytes(data) for data in ((3, 24, 0, 0), (26, 24, 0, 0), (194, 3, 0, 0),
                                        (194, 0, 15, 0), (194, 0, 14, 0), (0, 0, 128, 96))]
    for name, address in (("switch_rumble_wireless", 0x1E0564A), ("switch_rumble_usb", 0x1E05464)):
        # Compare each change, including the biased and expanded levels,
        # the two fixed presets and the rewrite of the high-band pair.
        for data in [(0, 0, 3, 75), (0, 0, 1, 65), (0, 0, 95, 96), (0, 0, 71, 87),
                     (0, 0, 64, 82), (0, 0, 3, 114), (0, 0, 90, 87), (0, 0, 23, 90),
                     (0, 0, 23, 91), (0, 0, 27, 91), (0, 0, 75, 87), (0, 0, 23, 87),
                     (0, 0, 64, 114), (0, 0, 192, 114), (0, 0, 218, 87), (0, 0, 51, 114),
                     (128, 140, 51, 114), (128, 141, 51, 114), (240, 2, 51, 114),
                     (0, 3, 51, 114), (120, 88, 64, 82), (120, 89, 64, 82),
                     (28, 75, 71, 87), (3, 24, 0, 0), (194, 0, 15, 0)]:
            require(original.decode(address, bytes(data)) == candidate.decode(name, bytes(data)),
                    f"{name} history order {data}")
            counts["band history order"] += 1
        # A request arriving between the two low-band reads changes only
        # the amplitude used for this motor.
        for frequency, level, next_level in ((64, 82, 114), (51, 114, 65), (192, 82, 65)):
            band = bytes((0, 0, frequency, level))
            replacement = bytes((0, next_level))
            expected = original.decode(address, band, replacement, after_frequency=True)
            actual = candidate.decode(name, band, replacement, after_frequency=True)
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
            expected = original.decode(address, band, replacement)
            require(expected == candidate.decode(name, band, replacement),
                    f"{name} sampled low band {band.hex()} -> {replacement.hex()}")
            counts["band replacement"] += 1
        for band in itertools.chain(special, band_vectors(exhaustive), (rng.randbytes(4)
                                                                       for _ in range(256))):
            history = rng.randbytes(2)
            for device in (a, b):
                device.store(0x72D8, history)
                device.store(INPUT, band)
            left = a.call(address, INPUT)
            right = b.call(name, INPUT)
            require((left, a.load(0x72D8, 2), a.load(INPUT, 4)) ==
                    (right, b.load(0x72D8, 2), b.load(INPUT, 4)),
                    f"{name} {band.hex()} history {history.hex()}: {left} != {right}")
            counts[name] += 1
    return counts, a.coverage()


class PacketObserver(Machine):
    """Capture the writes visible while an incoming vibration request is copied."""
    def run(self, count):
        steps = super().run(1)
        packet = self.load(CONTROLLER + 804, 10)
        if not self.frames or packet != self.frames[-1]:
            self.frames.append(packet)
            if self.flip and len(self.frames) == 2:
                self.write(CONTROLLER + 520, "B", 1 - self.usb)
        return steps

    def receive(self, usb, request, flip):
        self.usb, self.flip = usb, flip
        self.store(CONTROLLER, bytes(844))
        self.write(CONTROLLER + 520, "B", usb)
        self.write(CONTROLLER + 312, "B", 1)
        self.store(INPUT, (b"" if usb else b"?" * 9) + request)
        self.frames = []
        self.call(self.symbols.get("switch_rumble_receive", 0x1E05E04), INPUT)
        return self.frames


def compare_packets(elf, app):
    factory, rebuilt = PacketObserver(app=app), PacketObserver(elf=elf)
    request = bytes(range(1, 11))
    expected = [request[:i] + bytes(10 - i) for i in range(11)]
    for usb, flip in itertools.product((0, 1), repeat=2):
        require(factory.receive(usb, request, flip) == expected, "Factory vibration copy order")
        require(rebuilt.receive(usb, request, flip) == expected, "Switch vibration byte order")

    pair = KernelPair(elf, app, ((CONTROLLER, 844), (0x72D8, 2), (INPUT, 20)), Feedback)
    rng = random.Random(0x1E0574C)
    for usb, override, profile, timeout, kick, flags in itertools.product(
            (0, 1), (0, 1), (0, 96, 144, 184, 224, 7), (0, 1, 4, 5, 20), (0, 1), range(4)):
        initial = rng.randbytes(844)
        data = (rng.randbytes(2) + (bytes((128, 100, 0, 0)) if flags & 1 else bytes(4)) +
                (bytes((194, 0, 15, 0)) if flags & 2 else bytes(4)))
        for device in pair.both:
            device.store(CONTROLLER, initial)
            device.write(CONTROLLER + 520, "B", usb)
            device.write(LATCHES, "B3xB3xB", flags & 1, flags >> 1, override)
            device.write(RUMBLE, "4B2xB", kick, kick, timeout, timeout, profile)
            device.store(INPUT, (b"" if usb else bytes(9)) + data)
        pair.call("switch_rumble_receive", 0x1E05E04, INPUT)
    return pair.results()


if __name__ == "__main__":
    import sys
    from machine import reference

    cases, visited = compare_bands(sys.argv[1], reference(sys.argv[2]), exhaustive=True)
    print(f"Rumble field sweeps {dict(cases)}, {len(visited)} instruction bytes visited")
