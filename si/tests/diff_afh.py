"""Check Classic piconet tracking and AFH maps on all three radio frames."""

from itertools import permutations, product
from random import Random

from diff_classic_clock import CLOCK, SLOTS, fire
from diff_discovery import DATA, DiscoveryPort, setup as discovery_setup
from diff_exchange import ALLOCATED, EXCHANGE, FRAMES, HOP, PHASE
from diff_sniff import FIRST, SECOND, LINKS, setup
from machine import require

MAP = DATA + 64
WINDOW = 0x1C0028
AFH = 0x1C0090


def compare(elf, app):
    pair = setup(elf, app)
    rng = Random(0x1E2279C)
    for slot in (2, 0, 1):
        frame = FRAMES + 180*slot
        masks = [bytes(10), bytes([255])*9+b"\x7f", b"\x55"*10, b"\xaa"*9+b"\x2a"]
        for mask in [*masks, *[rng.randbytes(10) for _ in range(64)]]:
            for cpu in pair.both:
                cpu.store(MAP, mask)
            pair.call("afh_apply", 0x1E2279C, frame, MAP, budget=10000)
            index = pair.factory.load(HOP, 3).index(1 << slot)
            mode, flags = pair.factory.read(frame+12, "BB")
            require(mode >> 6 == index+1 and flags & 64, "Active AFH bank")
            bank = EXCHANGE+32+80*(index+1)
            active = bytes(i for parity in range(2) for i in range(parity, 80, 2)
                           if mask[i//8] & (1 << (i%8)))
            require(pair.factory.load(bank, 80) == active.ljust(80, b"\0"), "Channel remapping order")
            words = [pair.factory.regs[AFH+12*index+4*i].to_bytes(4, "little") for i in range(3)]
            require(b"".join(words) == mask+bytes([0, len(active)]), "AFH mask and count")
    for timing, active, offset in product((0, 2), (0, 1), (0, 14, 30)):
        for cpu in pair.both:
            cpu.write(FIRST+75, "B", 2)
            cpu.write(FIRST+120, "I", DATA)
            cpu.write(SECOND+124, "I", DATA if active else 0)
            cpu.write(DATA+4, "BxHHH", timing, offset, 32, 5)
        for instant in (0, 1, 8, 27, 32, 100, 0x7ffffff):
            pair.call("afh_sniff_delay", 0x1E27AA2, LINKS, instant, result=True)
    for cpu in pair.both:
        cpu.write(LINKS+9, "B", 255)
        cpu.write(FIRST+75, "B", 0)
        cpu.write(FRAMES+48, "I", 0)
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
        pair.call("afh_schedule", 0x1E22948, LINKS, instant, 1, MAP, budget=15000)
        index, = pair.factory.read(LINKS+9, "B")
        if (now, instant) in delays:
            delay = None if index == 255 else pair.factory.regs[SLOTS+4*(index+1)] - now
            require(delay == delays[now, instant], "AFH immediate or timed switch")
        if index != 255:
            fire(pair, pair.factory.regs[SLOTS+4*(index+1)], 1 << index)
            require(pair.factory.read(LINKS+9, "B") == (255,), "Release AFH timer")
        mode, flags = pair.factory.read(FRAMES+12, "BB")
        pair.call("afh_schedule", 0x1E22948, LINKS, instant, 0, MAP)
        require(pair.factory.read(FRAMES+12, "BB") == (mode & ~64, flags & ~64),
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
            frames = [pair.call("radio_frame_alloc", 0x1E21888, result=True) for _ in order]
            require(frames == [FRAMES+180*i for i in range(3)], "Reserve three frames")
            for bank, slot in enumerate(order):
                pair.call("afh_apply", 0x1E2279C, frames[slot], MAP, budget=10000)
                owners[bank] = 1 << slot
                check()
            for slot in order:
                pair.call("afh_apply", 0x1E2279C, frames[slot], MAP, budget=10000)
                check()
            for bank in release:
                pair.call("radio_frame_release", 0x1E21AC0, frames[order[bank]])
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
        cpu.write(LINKS+228, "I", frame)
        cpu.write(LINKS+12, "B", wide)
        cpu.write(LINKS+50, "hhh", 0, 0, 0)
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
    pair.call("radio_sync_rx", 0x1E22688, LINKS)
    require(not any(scripted), "The slot count is sampled again after updating the bit offset")
    require(pair.factory.read(LINKS+50, "hhh") == (2, 627, 3 if wide else 0),
            "Preamble phase and wide-window slot correction")
    for cpu in pair.both:
        cpu.cpu.set_mmio(cpu.mmio)
        cpu.write(LINKS+228, "I", FRAMES)


def compare_sync(elf, app):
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
            cpu.write(LINKS+50, "h", previous)
            cpu.write(FRAMES+58, "H", bit | (frame[59] & 224) << 8)
            cpu.regs[WINDOW] = frame[10] if wide else 0
        pair.call("radio_sync_rx", 0x1E22688, LINKS)
    # Follow the selected frame through an early or late reception. A
    # 324 us separation is still in the same slot. The next tick crosses it.
    for previous, bit, correction in ((299, 701, 0), (299, 702, -1),
                                      (325, 79, 0), (325, 78, 1)):
        for cpu in pair.both:
            cpu.write(FRAMES+48, "I", 0)
            cpu.write(FRAMES+58, "H", bit)
            cpu.write(LINKS+12, "BBB", 0, 0, 0)
            cpu.write(LINKS+50, "hhh", previous, 0, 0)
            cpu.regs[WINDOW] = 0
        pair.call("resume_connection", 0x1E25DEA, LINKS+200, result=True)
        pair.call("radio_sync_rx", 0x1E22688, LINKS)
        require(pair.factory.read(LINKS+54, "h") == (correction,) and
                pair.factory.read(FRAMES+48, "i") == (-correction,) and
                pair.factory.read(PHASE, "B") == (correction & 1,),
                "Clock correction and active frame phase at the slot boundary")
    for phase, testing in product((0, 1), (0, 1)):
        for cpu in pair.both:
            cpu.write(FRAMES+48, "HH", phase, phase ^ 1)
            cpu.write(LINKS+276, "I", DATA if testing else 0)
        pair.call("resume_connection", 0x1E25DEA, LINKS+200, result=True)
        require(pair.factory.read(PHASE, "B") == (phase,), "Resume on low clock word parity")
        pair.call("pause_connection", 0x1E25E0C, LINKS+200, result=True)
        pair.call("pause_connection", 0x1E25E0C, LINKS+200, result=True)
    return pair.results()
