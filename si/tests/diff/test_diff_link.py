"""Compare independent PI32v2 runs of the factory and reconstructed dispatchers."""

import itertools
import random
from collections import Counter

from addresses import at
from board import BOARD, BUFFER, COMPLETE, CONTROLLER, INPUT, MODE, TX, Board, controller, packet
from machine import require

# Guard both ends of the RAM windows, including the upload destination.
WINDOWS = [(BOARD - 8, 128), (TX - 32, 72), (MODE - 8, 20), (CONTROLLER - 8, 5016),
           (INPUT - 8, 48), (BUFFER - 8, 432)]


class ReportBoard(Board):
    ordered_windows = WINDOWS
    feedback_start = None

    def run(self, count):
        if self.feedback_start is None:
            return super().run(count)
        if self.cpu.pc == self.feedback_start:
            self.feedback_tick = 0
        # Change both levels together before each step. A paired instruction
        # counts as one step, regardless of its execution time on hardware.
        if self.feedback_tick is not None:
            self.feedback_tick = (self.feedback_tick + 1) & 255
            self.write(at("board", "left"), "BB", self.feedback_tick, self.feedback_tick)
        return super().run(1)

    def live_report(self, contacts):
        previous = self.pins[0]
        self.pins[0] = previous & ~(contacts << 8)
        self.feedback_tick = None
        self.feedback_start = self.report
        start = self.cpu.steps
        self.call(self.report)
        self.feedback_start = None
        self.pins[0] = previous
        require(self.feedback_tick is not None, "Motor producer started")
        payload = self.load(at("main_tx", "payload"), 10)
        require(self.load(TX, 32) == packet(0x24, payload), "Feedback report checksum")
        require(payload[5] == (1 if contacts & 1 else contacts), "PA8 takes priority over PA9")
        left, right = payload[8:10]
        require((left - right) % 256 == 3, "Two steps between motor samples")
        return left, right, self.cpu.steps - start


class Comparison:
    def __init__(self, elf, app):
        self.original = ReportBoard(app=app)
        self.rebuilt = ReportBoard(elf=elf)
        self.rng = random.Random(0x3605)
        self.count = Counter()

    def check_accesses(self, label):
        if self.original.ram_order is not None:
            self.original.ram_order.check(self.rebuilt.ram_order, label)

    def run(self, family, frame, *, length=32, gate=1, mode=18, connected=0, state=0,
            pending=0, disconnect=0, flags=0, cached=0, model=130, read=32, write=None,
            upload=None, display=None, direct=False, wireless=None):
        initial = [(addr, self.rng.randbytes(length)) for addr, length in WINDOWS]
        model_record = self.rng.randbytes(16) + bytes([model]) + self.rng.randbytes(15)
        reads = [self.rng.getrandbits(32) for _ in range(26)]
        triggers = self.rng.randrange(4)

        def execute(device):
            for addr, buf in initial:
                device.store(addr, buf)
            device.write(controller("stage"), "I", gate)
            device.write(controller("mode"), "B", mode)
            device.write(controller("input_power"), "B", connected)
            device.write(controller("link_state"), "B", state)
            device.write(controller("pending_mode"), "I", pending)
            device.write(controller("disconnect_pending"), "B", disconnect)
            device.write(controller("flags"), "I", flags)
            device.write(controller("model_loaded"), "B", cached)
            device.write(controller("identity.model"), "B", model)
            device.model_record = model_record
            device.read_size = read
            device.write_result = write
            device.reads = iter(reads)
            device.trigger = triggers
            if upload:
                slot, ptr, capacity, index, used, callback = upload
                device.write(slot, "IHBBHHI", ptr, capacity, index, 0, used, 0, callback)
            if display:
                # A duplicate acknowledges the cached state without resetting
                # the live enable flag. Give them different starting values.
                device.write(at("board", "display_enabled"), "I", 1 - (display[2] & 1))
                device.store(at("board", "display"), display)
            if wireless:
                # Compare elapsed guest steps too. The link bit test affects
                # when a pending request returns to the SPI dispatcher.
                start = device.cpu.steps
                device.call("select_wireless", *wireless)
                result = device.cpu.steps - start
            elif direct:
                result = device.call(device.report)
            else:
                result = device.transfer(frame, length)
            return (result, device.events, device.terminated,
                    [device.load(addr, size) for addr, size in WINDOWS])

        context = f"{family} case {self.count[family]}, frame={frame!r}, length={length}"
        try:
            expected = execute(self.original)
            actual = execute(self.rebuilt)
            self.check_accesses(context)
            require(expected[:3] == actual[:3], f"{expected[:3]!r} != {actual[:3]!r}")
            for (addr, _), before, after in zip(WINDOWS, expected[3], actual[3]):
                if before != after:
                    i = next(i for i, (x, y) in enumerate(zip(before, after)) if x != y)
                    raise AssertionError(f"RAM {addr+i:#x}: {before[i]:#x} != {after[i]:#x}")
        except Exception as error:
            raise AssertionError(context) from error
        self.count[family] += 1

    def report_services(self):
        for state, flags, power, contacts in itertools.product(
                (0, 1, 2, 255), (0, 0x80, 0x2000, 0x2080), range(2), range(4)):
            samples = []
            for device in (self.original, self.rebuilt):
                device.write(controller("link_state"), "B", state)
                device.write(controller("flags"), "I", flags)
                device.write(controller("input_power"), "B", power)
                samples.append(device.live_report(contacts))
            self.check_accesses("live feedback")
            require(samples[0] == samples[1], "Motor samples or report timing differ")
            self.count["live feedback"] += 1

        for previous, linked in itertools.product((0, 1, 2, 3, 255), (0, 1)):
            for device in (self.original, self.rebuilt):
                device.write(at("board", "pairing"), "B", previous)
                device.write(controller("flags"), "I", linked << 13)
                device.call("board_update_pairing")
                expected = 1 if linked else 0 if previous == 1 else previous
                require(device.read(at("board", "pairing"), "B") == (expected,),
                        "Pending pairing status")
            self.check_accesses("pairing status")
            self.count["pairing status"] += 1

        for address, command in itertools.product((0, INPUT), (0, 0x20, 0x24, 0xff)):
            for device in (self.original, self.rebuilt):
                device.store(INPUT - 1, b"\xff" * 34)
                device.call("frame_init", address, command)
                initial = bytes((0x5a, 0xa5, command, 32)) + bytes(28)
                expected = initial if address else b"\xff" * 32
                require(device.load(INPUT - 1, 34) == b"\xff" + expected + b"\xff",
                        "Unstaged frame and guards")
            self.check_accesses("frame initialization")
            self.count["frame initialization"] += 1

        for device in (self.original, self.rebuilt):
            require(device.call("frame_checksum", 0) == 0,
                    "Checksum without a frame")
        self.check_accesses("Null checksum input")
        self.count["null checksum"] += 1

        # The first model query loads record 21, even without an IDENTIFY
        # frame. A short read caches the default until the next boot.
        for size, expected in ((32, 145), (31, 128)):
            for device in (self.original, self.rebuilt):
                device.write(controller("model_loaded"), "B", 0)
                device.model_record = bytes(range(16)) + b"\x91" + bytes(15)
                device.read_size = size
                require(device.call("identity_model") == expected and
                        device.events == [("read", 21, 32)],
                        "Initial model query")
                require(device.read(controller("model_loaded"), "B") == (1,), "Model cached")
                device.model_record = bytes(32)
                require(device.call("identity_model") == expected and not device.events,
                        "Cached model query")
            self.check_accesses("Lazy model lookup")
            self.count["model lookup"] += 2

    def cases(self):
        self.report_services()
        self.run("invalid", None)
        frame = packet(0x23, bytes([5, 0x36, 130]))
        for size in (0, 1, 2, 3, 4, 31, 33, 255, 0xFFFFFFFF):
            self.run("invalid", frame, length=size)
        for i in range(32):
            for bit in range(8):
                bad = bytearray(frame)
                bad[i] ^= 1 << bit
                self.run("invalid", bad)
        for command in set(range(256)) - {0x20, 0x22, 0x23, 0x24, 0x31, 0x32, 0x33}:
            self.run("unsupported", packet(command, self.rng.randbytes(27)))

        for group, action, pending, conn, state, disc, flags, gate in itertools.product(
                (0, 1, 2, 3, 4, 5, 6, 255), (0, 1, 2, 3, 255), (0, 3), (0, 1),
                (0, 1), (0, 1), (0, 128), (0, 1)):
            self.run("select", packet(0x20, bytes([group, action])), pending=pending,
                     connected=conn, state=state, disconnect=disc, flags=flags, gate=gate)
        # The dispatcher filters out unknown groups and actions. Reach the
        # selector directly to check its own defaults and link bit test.
        for group, request, pending, state in itertools.product(
                (0, 1, 2, 3, 4, 5, 0x101), (0, 1, 2, 3, 0x103), (0, 1), (0, 1, 2, 255)):
            self.run("wireless selector", None, wireless=(group, request),
                     connected=1, pending=pending, state=state)
        for action, disc, gate in itertools.product(range(256), (0, 1), (0, 1)):
            self.run("pair", packet(0x22, bytes([action])), disconnect=disc, gate=gate)
        for version, model, cached, stored, read, gate in itertools.product(
                (0, 0x7228), (0, 128, 130, 144, 145, 146, 255), (0, 1), (128, 130, 145, 255),
                (-1, 0, 31, 32), (0, 1)):
            data = version.to_bytes(2, "little") + bytes([model]) + self.rng.randbytes(13)
            self.run("identify", packet(0x23, data), cached=cached, model=stored,
                     read=read, write=-1 if model == 144 else None, gate=gate)
        for version in (1, 0xFF, 0x100, 0x8000, 0xFF00, 0xFFFF):
            data = version.to_bytes(2, "little") + bytes([144]) + self.rng.randbytes(13)
            self.run("main version", packet(0x23, data))
        for direct, mode, flags, conn, state, gate in itertools.product(
                (False, True), (15, 18, 19, 20), (0, 128, 0x2000, 0x2080), (0, 1),
                (0, 1, 2, 255), (0, 1)):
            self.run("poll" if direct else "exchange", packet(0x24, self.rng.randbytes(27)),
                     mode=mode, flags=flags, connected=conn, state=state, gate=gate, direct=direct)
        # With power present the report tests only bit zero of the link
        # byte. Check both values of the host flag for every input byte.
        for state, flags in itertools.product(range(256), (0, 0x80)):
            self.run("report link", None, direct=True, connected=1, state=state, flags=flags)
        for command, slot, capacity in [(0x31, at("board", "animation"), 400),
                                        (0x33, at("board", "colors"), 100)]:
            # A full final payload fits exactly. Exercise every length byte
            # with an in-progress transfer on the real port capacity.
            for size in range(256):
                data = bytes([3, 4, size]) + self.rng.randbytes(24)
                self.run("upload length", packet(command, data),
                         upload=(slot, BUFFER, capacity, 3, capacity - 24, COMPLETE))
            # Place a short destination over the request header, clear of
            # the source bytes. This reveals which fields SI reloads.
            self.run("upload header reuse", packet(command, bytes([0, 1, 3, 0x21, 32, 42])),
                     upload=(slot, INPUT+2, 3, 0, 0, COMPLETE))
            for index, total, size, used in itertools.product(
                    (0, 1, 2, 254, 255), (0, 1, 2, 3, 255), (0, 1, 23, 24, 25, 255),
                    (0, 1, 376, 377, 400, 65535)):
                data = bytes([index, total, size]) + self.rng.randbytes(24)
                self.run("upload", packet(command, data),
                         upload=(slot, BUFFER, 400, index, used, COMPLETE))
            for ptr, callback, index in [(0, COMPLETE, 0), (BUFFER, 0, 0), (BUFFER, COMPLETE, 3)]:
                self.run("upload", packet(command, bytes([0, 1, 1, 42])),
                         upload=(slot, ptr, 400, index, 0, callback))
        for icon, link, enabled, battery, mode in itertools.product(
                (0x31, 0x32, 0x23, 0x14, 0xFF), (0, 1, 2, 3, 4), (0, 1, 2),
                (0, 1, 2, 4, 0x10, 0x12, 0x14, 0x2F, 0xFF), (0, 1, 2, 3, 4, 5, 6)):
            status = bytes([icon, link, enabled, battery, mode])
            self.run("display", packet(0x32, status), cached=1,
                     model=self.rng.choice([130, 144, 145]))
        # Connected and charging paths interpret the two nibbles separately.
        for enabled, battery in itertools.product((0, 1), range(256)):
            status = bytes([1, 1, enabled, battery, 3])
            self.run("display battery", packet(0x32, status), cached=1, model=145)
        for enabled, mode in itertools.product((0, 1, 2, 255), (*range(7), 255)):
            status = bytes([1, 1, enabled, 2, mode])
            self.run("cached display", packet(0x32, status), display=status)

        # Finish by isolating the dispatcher from upload_append. The two
        # successful return codes are the only ones which echo the index.
        for device in (self.original, self.rebuilt):
            device.hook("upload_append", lambda *_: result)
        statuses = (*range(256), 0x102, 0x103, 0xFFFFFFFF)
        for command, result in itertools.product((0x31, 0x33), statuses):
            self.run("upload result", packet(command, bytes([3, 4, 1, 42])))


def test_link(elf, app):
    comparison = Comparison(elf, app)
    comparison.cases()
    ram = comparison.original.ram_order
    if ram is not None:
        require(not ram.events and not comparison.rebuilt.ram_order.events,
                "Unchecked RAM accesses")
        print(f"ReportBoard ordered factory RAM: {ram.reads} reads, {ram.writes} writes, "
              f"{ram.transfers} ROM spans",
              flush=True)
    return comparison.count, comparison.original.coverage()
