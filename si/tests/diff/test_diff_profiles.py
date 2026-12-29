"""Compare the stored host selection and axis calibration at dongle startup."""

import itertools
import random

from addresses import at, field
from board import CONTROLLER, controller
from dongle_start import run_stage
from machine import require
from records import PartialRecords, Records
from test_diff_memory import MemoryPair


def test_history(elf, app):
    # Isolate the call from the variable stack depth of the boot sequence.
    # A short read leaves the rest of the caller's local buffer unchanged.
    peers, size = controller("le_peers"), 382
    pair = MemoryPair(elf, app, ((peers-1, size),), PartialRecords)
    rng = random.Random(104)
    data = rng.randbytes(size)
    for length in range(size+1):
        stack = rng.randbytes(512)
        for cpu in pair.both:
            cpu.store(cpu.call_stack-len(stack), stack)
            cpu.store(peers-1, b"!"*size)
            cpu.records[104] = data[:length]
        pair.call("profiles_load_peers")
        for cpu in pair.both:
            (key, start, count), = cpu.events
            offset = start - (cpu.call_stack-len(stack))
            require((key, count) == (104, size) and 0 <= offset <= len(stack)-size,
                    "History read into the stack")
            record = data[:length] + stack[offset+length:offset+size]
            require(cpu.load(peers-1, size) == b"!" + record[2:] + b"!", "LE history payload")
    return pair.results()


def test_settings(elf, app):
    slot = at("runtime", "startup_slot")

    class Settings(PartialRecords):
        changes = None

        def run(self, count):
            if self.changes is None:
                return super().run(count)
            # The startup overrides hide the stored values on return.
            ran = super().run(1)
            state = tuple(self.load(address, 1)[0] for address in
                          (controller("startup_option"), controller("rumble.profile"),
                           controller("wake_variant"), slot))
            if not self.changes or state != self.changes[-1]:
                self.changes.append(state)
            return ran

    pair = MemoryPair(elf, app, ((CONTROLLER, 48), (slot, 1)), Settings)
    previous = bytes([0x55, 9, 8, 42, 1, 0xc6]) + bytes(18)
    records = [bytes([signature, 7, index, 23, 0, wake]) + bytes(18)
               for signature, index, wake in itertools.product((0, 0x55), (0, 8, 9, 255),
                                                               (0xc6, 0, 255))]
    partial = bytes([0x55, 7, 9, 23, 0, 0x80]) + bytes(18)
    records.extend(partial[:length] for length in range(len(partial)))
    for record in records:
        for cpu in pair.both:
            cpu.store(CONTROLLER, b"!"*48)
            cpu.write(slot, "B", 0xee)
            cpu.records[123] = record
            # The first record is complete and shows where the buffer is.
            if cpu.events:
                (_, buffer, _), = cpu.events
                cpu.store(buffer, previous)
            cpu.changes = []
        pair.call("records_load_settings")
        a, b = pair.both
        require(a.changes == b.changes, "Settings restore order")
        data = record + previous[len(record):]
        valid = data[0] == 0x55
        selected = data[2] if valid and data[2] <= 8 else 0
        source = 0xc6 if valid and data[5] == 0xc6 else 0xff
        require(a.changes[-1] == (4, 184, source, selected), "Settings defaults")
        if valid:
            require((data[1], data[3], data[5], selected) in a.changes, "Startup overrides")
    return pair.results()


class Profiles(Records):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        # Input scanning and Switch calibration have their own hardware
        # fixtures. Keep both peer reads and all of the startup defaults.
        self.startup_image = kwargs
        self.hook("switch_load_calibration", lambda *_: None)

    switch_on_save = False

    def write_record(self, key, src, size, unused):
        if key == 120 and self.switch_on_save:
            self.write(controller("mode"), "B", 15)
            self.write(controller("alternate_peer"), "B", 1)
        return super().write_record(key, src, size, unused)

    def active_peer(self):
        return self.load(controller("link_key"), 16) + self.load(controller("peer_address"), 6)

    def restore(self):
        run_stage(self, self.startup_image, "gamepad_sample", "channels_reset")


def test_peer_fallback(elf, app):
    class BootProfiles(Profiles, PartialRecords):
        # What the stack holds where a short record does not reach. Record
        # 116 is the first of three in the largest buffer.
        residue = b""

        def read_record(self, key, dst, size, unused):
            if key not in (119, 120) and self.cpu.get_reg("sp") <= dst < self.call_stack:
                self.store(dst, self.residue * (88 if key == 116 else size))
            return super().read_record(key, dst, size, unused)

    pair = MemoryPair(elf, app, ((CONTROLLER, 6000), (at("runtime", "startup_slot"), 1)),
                      BootProfiles)
    rng = random.Random(0x1E0373E)
    # A short record leaves the tail of the preceding read in the shared
    # scratch buffer. Make each possible source select a different mode.
    last = bytes([0x53, 20, 1, 0]) + rng.randbytes(18)
    peers = bytes([0x53, 19, 0, 1]) + rng.randbytes(84)
    profile = bytes([0x53, 15, 5, 0])
    for fill, first, count, length in itertools.product((0, 0x53, 0xff), (0, 22),
                                                       (0, 1, 2, 21, 22, 23, 87, 88), range(5)):
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6000))
            cpu.residue = bytes([fill])
            cpu.records = {104: bytes(382), 126: b"", 116: last[:first], 119: peers[:count],
                           120: profile[:length], 123: b"", 118: b"", 117: b""}
            cpu.restore()
            reads = {key: dst for key, dst, _ in cpu.events}
            require(reads[116] == reads[119] == reads[120], "Shared profile record")
        pair.check("partial profile reads")
        previous = last[:first] + bytes([fill])*(88-first)
        slots = peers[:count] + previous[count:]
        choice = profile[:length] + slots[length:4]
        mode = choice[1] if choice[0] == 0x53 else 18
        slot = {19: 0, 18: 1, 15: 3 if choice[3] else 2}.get(mode)
        active = previous[:22] if slot is None else slots[22*slot:22*(slot+1)]
        cpu = pair.factory
        expected_mode = mode if mode in (15, 18, 19, 20) else 18
        require(cpu.read(controller("mode"), "B") == (expected_mode,), "Partial startup mode")
        require(cpu.load(controller("peers"), 88) == slots, "Partial peer list")
        require(cpu.active_peer() == active, "Selection from partial records")
    return pair.results()


def test_profiles(elf, app):
    rng = random.Random(0x1E03708)
    pair = MemoryPair(elf, app, ((CONTROLLER, 6000), (at("runtime", "startup_slot"), 1)), Profiles)
    sticks = field("Controller.sticks")
    for valid, mode, option, alternate in itertools.product(
            (False, True), (0, 14, 15, 16, 17, 18, 19, 20, 21, 255), (0, 5), (0, 1, 255)):
        state = rng.randbytes(6000)
        profile = bytes([0x53 if valid else 0x55, mode, option, alternate])
        records = {104: rng.randbytes(382), 116: rng.randbytes(22), 119: rng.randbytes(88),
                   120: profile, 123: bytes([0x55])+rng.randbytes(23),
                   126: bytes([0x55 if alternate else 0])+rng.randbytes(51),
                   118: bytes([0x53 if option else 0])+rng.randbytes(53), 117: rng.randbytes(2)}
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.records.update(records)
        pair.call("profiles_load_peers")
        for cpu in pair.both:
            require(cpu.load(controller("le_peers"), 380) == records[104][2:], "All ten LE peers")
            cpu.restore()
        pair.check("profiles_restore")
        a, b = pair.both
        require(a.events == b.events and
                [e[1] for e in a.events] == [104, 126, 116, 119, 120, 123, 118, 117],
                "Startup reads")
        selected = mode if valid else 18
        slot = {19: 0, 18: 1, 15: 3 if alternate else 2}.get(selected)
        peer = records[116] if slot is None else records[119][22*slot:22*slot+22]
        require(a.active_peer() == peer, "Active peer")
        require(a.load(controller("local_key"), 16) ==
                (records[126][4:20] if alternate else bytes(16)),
                "Flashplay profile validation")
        require(a.load(controller("sticks"), 24) ==
                (records[118][26:50] if option else state[sticks:sticks+24]),
                "Stick calibration validation")
        require(a.read(controller("mode"), "B") ==
                (selected if selected in (15, 18, 19, 20) else 18,),
                "Restored mode")

    for cpu in pair.both:
        cpu.hook("os_time_dly",
                 lambda ticks, *_, cpu=cpu: cpu.events.append(("delay", ticks)))
    # Where profiles_save finds each member in the random state.
    key, address, peer_option, delay = (field(f"Controller.{name}") for name in
                                        ("link_key", "peer_address", "peer_option", "peer_delay"))
    for mode, alternate, dirty, connected in itertools.product(
            (0, 14, 15, 16, 17, 18, 19, 20, 21, 255), (0, 1, 255), (0, 1, 255), (0, 1)):
        state = bytearray(rng.randbytes(6000))
        for name, value in (("alternate_peer", alternate), ("mode", mode),
                            ("peer_state", connected), ("profile_dirty", dirty)):
            state[field(f"Controller.{name}")] = value
        for cpu in pair.both:
            cpu.store(CONTROLLER, state)
            cpu.records.update(records)
        pair.call("profiles_save")
        a, b = pair.both
        require(a.events == b.events and a.records == b.records, "Profile write sequence")
        if not dirty:
            require(not a.events, "Clean profiles")
            continue
        slot = {19: 0, 18: 1, 15: 3 if alternate else 2}.get(mode)
        keys = [126, 116, 120] + ([119] if slot is not None else [])
        require([e[1] for e in a.events[:-1]] == keys and a.events[-1] == ("delay", 1),
                "Profile writes before task delay")
        peer = state[key:key+16] + state[address:address+6]
        require(a.records[116] == peer and
                a.records[120] == bytes([0x53, mode, state[peer_option], alternate]),
                "Selected profile")
        if slot is not None:
            require(a.records[119][22*slot:22*slot+22] == peer, "Classic slot update")
        require(a.read(controller("peer_delay"), "B") ==
                (30 if mode == 20 and not connected else state[delay],),
                "Flashplay countdown")
        for cpu in pair.both:
            cpu.store(CONTROLLER, bytes(6000))
            cpu.restore()
        pair.check("profiles_round_trip")
        require(a.active_peer() == peer, "Peer round trip")
    # Selection can change while the storage router saves record 120.
    for cpu in pair.both:
        cpu.switch_on_save = True
        cpu.store(CONTROLLER, bytes(6000))
        cpu.write(controller("profile_dirty"), "B", 1)
        cpu.write(controller("mode"), "B", 18)
        cpu.store(controller("link_key"), bytes(range(16)))
    pair.call("profiles_save")
    for cpu in pair.both:
        require(cpu.records[120] == bytes((0x53, 18, 0, 0)), "Saved mode precedes callback")
        require(cpu.records[119] == bytes(66) + bytes(range(16)) + bytes(6),
                "Peer slot follows live mode and alternate flag")
    return pair.results()
