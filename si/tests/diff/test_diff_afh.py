"""Check Classic piconet tracking and AFH maps on all three radio frames."""

from itertools import permutations, product
from random import Random

from addresses import at, field
from machine import require
from test_diff_classic_clock import CLOCK, SLOTS, fire
from test_diff_discovery import DATA, DiscoveryPort, setup as discovery_setup
from test_diff_exchange import ALLOCATED, EXCHANGE, FRAMES, HOP, PHASE, radio_frame
from test_diff_sniff import LINKS, classic, radio_link, setup

MAP = DATA + 64
WINDOW = 0x1C0028
AFH = 0x1C0090


def test_afh(elf, app):
    pair = setup(elf, app)
    rng = Random(0x1E2279C)
    for slot in (2, 0, 1):
        frame = FRAMES + 180*slot
        masks = [bytes(10), bytes([255])*9+b"\x7f", b"\x55"*10, b"\xaa"*9+b"\x2a"]
        for mask in [*masks, *[rng.randbytes(10) for _ in range(64)]]:
            for cpu in pair.both:
                cpu.store(MAP, mask)
            pair.call("afh_apply", frame, MAP, budget=10000)
            index = pair.factory.load(HOP, 3).index(1 << slot)
            mode, flags = pair.factory.read(frame + field("RadioFrame.mode"), "BB")
            require(mode >> 6 == index+1 and flags & 64, "Active AFH bank")
            bank = at("classic_exchange", "frequencies")+80*(index+1)
            active = bytes(i for parity in range(2) for i in range(parity, 80, 2)
                           if mask[i//8] & (1 << (i%8)))
            require(pair.factory.load(bank, 80) == active.ljust(80, b"\0"),
                    "Channel remapping order")
            words = [pair.factory.regs[AFH+12*index+4*i].to_bytes(4, "little") for i in range(3)]
            require(b"".join(words) == mask+bytes([0, len(active)]), "AFH mask and count")
    for timing, active, offset in product((0, 2), (0, 1), (0, 14, 30)):
        for cpu in pair.both:
            cpu.write(classic("mode"), "B", 2)
            cpu.write(classic("sniff"), "I", DATA)
            cpu.write(classic("esco", 1), "I", DATA if active else 0)
            cpu.write(DATA + field("SniffConnection.timing"), "BxHHH", timing, offset, 32, 5)
        for instant in (0, 1, 8, 27, 32, 100, 0x7ffffff):
            pair.call("afh_sniff_delay", LINKS, instant, result=True)
    for cpu in pair.both:
        cpu.write(radio_link("afh_timer"), "B", 255)
        cpu.write(classic("mode"), "B", 0)
        cpu.write(radio_frame("clock_offset_low"), "I", 0)
    # The instant is two slots past the intended interrupt. Deadlines
    # are even relative to the native clock, including across wrap.
    delays = {
        (0, 0x41eb002): 0x41eb000,
        (0, 0x41eb004): None,  # beyond the timer horizon, apply now
        (100, 97): 2,
        (100, 105): 2,
        (0x7fffffe, 7): 6,
    }
    for now, instant in product((0, 1, 100, 0x4000000, 0x7fffffe),
                                (0, 1, 2, 3, 7, 32, 97, 100, 102, 105, 0x41eb002, 0x41eb004,
                                 0x7ffffff)):
        for cpu in pair.both:
            cpu.regs[CLOCK] = now
        pair.call("afh_schedule", LINKS, instant, 1, MAP, budget=15000)
        index, = pair.factory.read(radio_link("afh_timer"), "B")
        if (now, instant) in delays:
            delay = None if index == 255 else pair.factory.regs[SLOTS+4*(index+1)] - now
            require(delay == delays[now, instant], "AFH immediate or timed switch")
        if index != 255:
            fire(pair, pair.factory.regs[SLOTS+4*(index+1)], 1 << index)
            require(pair.factory.read(radio_link("afh_timer"), "B") == (255,), "Release AFH timer")
        mode, flags = pair.factory.read(radio_frame("mode"), "BB")
        pair.call("afh_schedule", LINKS, instant, 0, MAP)
        require(pair.factory.read(radio_frame("mode"), "BB") == (mode & ~64, flags & ~64),
                "Disabling AFH leaves the upper bank bit intact")
    counts, coverage = pair.results()
    extra, visited = ownership(elf, app)
    counts.update(extra)
    coverage.update(visited)
    return counts, coverage


def ownership(elf, app):
    # A frame can own only one bank. Exercise every partial permutation
    # of the three owners through allocation, remapping and release.
    class HoppingPort(DiscoveryPort):
        ordered_windows = (*DiscoveryPort.ordered_windows, (EXCHANGE, 5128))

    pair = discovery_setup(elf, app, HoppingPort)
    for cpu in pair.both:
        cpu.store(MAP, b"\xff"*9+b"\x7f")
    owners = [0]*3
    seen = set()

    def check():
        banks = pair.factory.read(HOP, "BBB")
        require(banks == tuple(owners), "AFH bank ownership")
        seen.add(banks)

    check()
    for order in permutations(range(3)):
        # Allocation covers free bank 2 and a single owner in bank 0.
        # The two release orders cover both remaining cases of each.
        for release in ((0, 2, 1), (1, 0, 2)):
            frames = [pair.call("radio_frame_alloc", result=True) for _ in order]
            require(frames == [FRAMES+180*i for i in range(3)], "Reserve three frames")
            for bank, slot in enumerate(order):
                pair.call("afh_apply", frames[slot], MAP, budget=10000)
                owners[bank] = 1 << slot
                check()
            for slot in order:
                pair.call("afh_apply", frames[slot], MAP, budget=10000)
                check()
            for bank in release:
                pair.call("radio_frame_release", frames[order[bank]])
                owners[bank] = 0
                check()
            require(pair.factory.read(ALLOCATED, "B") == (0,), "AFH frame leaked")
    require(len(seen) == 1+9+18+6, "Missing AFH ownership state")
    return pair.results()


def sample_frame(pair, wide):
    # Expose the RAM descriptor through the emulator's I/O callback so
    # the two machines have to agree on access order and halfword width.
    frame = 0x1CF000
    scripted = []
    for cpu in pair.both:
        cpu.regs[WINDOW] = 0
        cpu.write(radio_link("frame"), "I", frame)
        cpu.write(radio_link("wide_window"), "B", wide)
        cpu.write(radio_link("last_bit_offset"), "hhh", 0, 0, 0)
        reads = [80, 3 << 13]
        scripted.append(reads)
        words = {48: 0x10, 50: 1, 52: 1}

        def access(address, width, write, value, cpu=cpu, reads=reads, words=words):
            field = address - frame
            if not 0 <= field < 180:
                return cpu.mmio(address, width, write, value)
            require(width == 2, "Receive descriptor halfword")
            if write:
                words[field] = value & 0xffff
            else:
                value = reads.pop(0) if field == 58 else words[field]
            cpu.accesses.append((address, write, value))
            return value

        cpu.cpu.set_mmio(access)
    pair.call("radio_sync_rx", LINKS)
    require(not any(scripted), "The slot count is sampled again after updating the bit offset")
    require(pair.factory.read(radio_link("last_bit_offset"), "hhh") == (2, 627, 3 if wide else 0),
            "Preamble phase and wide-window slot correction")
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.write(radio_link("frame"), "I", FRAMES)


def test_sync(elf, app):
    pair = setup(elf, app)
    for wide in (0, 1):
        sample_frame(pair, wide)
    rng = Random(0x1E22688)
    for previous, bit, wide, flags in product(
            (-313, -1, 0, 299, 300, 324, 325, 624), (0, 67, 78, 79, 400, 500, 624, 1023),
            (0, 1), (0, 4)):
        frame = bytearray(rng.randbytes(180))
        link = bytearray(rng.randbytes(92))
        link[10] = rng.choice((1, 3))
        link[12:15] = bytes([wide, 0, rng.choice((0, 0, 1))])
        link[39] = flags
        for cpu in pair.both:
            cpu.store(FRAMES, frame)
            cpu.store(LINKS, link)
            cpu.write(radio_link("last_bit_offset"), "h", previous)
            cpu.write(radio_frame("rx_bit"), "H", bit | (frame[59] & 224) << 8)
            cpu.regs[WINDOW] = frame[10] if wide else 0
        pair.call("radio_sync_rx", LINKS)
    # Follow the selected frame through an early or late reception. A
    # 324 us separation is still in the same slot. The next tick crosses it.
    for previous, bit, correction in ((299, 701, 0), (299, 702, -1),
                                      (325, 79, 0), (325, 78, 1)):
        for cpu in pair.both:
            cpu.write(radio_frame("clock_offset_low"), "I", 0)
            cpu.write(radio_frame("rx_bit"), "H", bit)
            cpu.write(radio_link("wide_window"), "BBB", 0, 0, 0)
            cpu.write(radio_link("last_bit_offset"), "hhh", previous, 0, 0)
            cpu.regs[WINDOW] = 0
        pair.call("resume_connection", radio_link("activity"), result=True)
        pair.call("radio_sync_rx", LINKS)
        require(pair.factory.read(radio_link("slot_correction"), "h") == (correction,) and
                pair.factory.read(radio_frame("clock_offset_low"), "i") == (-correction,) and
                pair.factory.read(PHASE, "B") == (correction & 1,),
                "Clock correction and active frame phase at the slot boundary")
    for phase, testing in product((0, 1), (0, 1)):
        for cpu in pair.both:
            cpu.write(radio_frame("clock_offset_low"), "HH", phase, phase ^ 1)
            cpu.write(radio_link("test"), "I", DATA if testing else 0)
        pair.call("resume_connection", radio_link("activity"), result=True)
        require(pair.factory.read(PHASE, "B") == (phase,), "Resume on low clock word parity")
        pair.call("pause_connection", radio_link("activity"), result=True)
        pair.call("pause_connection", radio_link("activity"), result=True)
    return pair.results()
