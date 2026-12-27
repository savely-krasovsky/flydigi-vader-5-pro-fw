"""BR/EDR hardware frames and coexistence with an imminent LE event."""

import random

from baseband import LINK
from diff_classic_clock import CLOCK, SLOTS, STATE, ClassicPort, WINDOWS
from diff_le import LePair, RADIOS
from diff_radio import CONFIG
from machine import require

EXCHANGE = 0x8D54
FRAMES = EXCHANGE + 368
BASE = 0x1CFC44
TRIM = 0x1E1920
FLAGS = 0x4F58
TIMER = 0x11324
HOP = EXCHANGE + 0x13F4
PHASE = EXCHANGE + 0x1407
ALLOCATED = PHASE - 1


class ExchangePort(ClassicPort):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update({BASE: EXCHANGE, TRIM: 0})

    def mmio(self, address, width, write, value):
        if address not in (BASE, TRIM, CLOCK):
            return super().mmio(address, width, write, value)
        require(not write and width == 4, "Exchange register width")
        value = self.reads[address].pop(0) if self.reads.get(address) else self.regs[address]
        self.accesses.append((address, write, value))
        return value


def setup(elf, app):
    return LePair(elf, app, (*WINDOWS, (EXCHANGE, 5128), (FLAGS, 4), (TIMER-4, 8)), ExchangePort)


def compare(elf, app):
    pair = setup(elf, app)
    for cpu in pair.both:
        cpu.store(EXCHANGE, random.Random(0x21888).randbytes(5128))
        cpu.write(ALLOCATED, "B", 0)
    for value in (0, 1, 0x7fff, 0xFFFF):
        for cpu in pair.both:
            cpu.regs[TRIM] = 0xFFF80000 | value << 13
        trim = pair.call("radio_read_trim", 0x1E16A54, result=True)
        require(trim == value & 63, "Analog trim")
    unused = pair.factory.load(EXCHANGE+32+79, 1)
    for zero_based in range(256):
        pair.call("radio_fill_channels", 0x1E2672E, zero_based)
        offset = 0 if zero_based else 2
        order = (*range(0, 80, 2), *range(1, 79, 2))
        require(pair.factory.load(EXCHANGE+32, 79) == bytes(i+offset for i in order), "RF channels")
        require(pair.factory.load(EXCHANGE+32+79, 1) == unused, "RF channel table padding")
    clocks = EXCHANGE + 5112
    pending = list(pair.factory.read(clocks, "III"))
    for index, offset in enumerate((-200, 0, 200)):
        for cpu in pair.both:
            cpu.write(CONFIG+16, "h", offset)
        frame = pair.call("radio_frame_alloc", 0x1E21888, result=True)
        require(frame == FRAMES+index*180, "Frame reservation")
        pending[index] = 0
        require(pair.factory.read(clocks, "III") == tuple(pending), "Reset only this frame's clock")
        require(pair.factory.read(frame+32, "HHHH") == (0x4010, 0x4010, 0x6007, 0x6007),
                "Both ACL banks start with matching control and headers")
        require(pair.factory.read(frame+76, "HH") == (0x83, 0x83), "Both eSCO status words")
        require(pair.factory.read(frame+112, "I") == (15,), "Initial gain")
        for level in (0, 2, 9, 15, 255):
            pair.call("radio_frame_power", 0x1E21868, frame, level)
        for rssi in (0, 799, 800, 1099, 1100, 1101, 65535):
            for initial in (0, 1, 5, 14, 15, 127, 128, 255):
                for cpu in pair.both:
                    cpu.write(frame+134, "H", rssi)
                pair.call("radio_gain", 0x1E21834, frame, 0, initial)
                pair.call("radio_gain", 0x1E21834, frame, 1, 0)
                level = min(15, initial) if initial < 128 else 0
                expected = min(15, max(0, level + (rssi < 800) - (rssi > 1100)))
                require(pair.factory.read(frame+112, "I") == (expected,), "Gain limits")
    require(pair.call("radio_frame_alloc", 0x1E21888, result=True) == 0, "Frame capacity")
    for index in range(3):
        frame = FRAMES+180*index
        for cpu in pair.both:
            cpu.write(HOP, "BBB", 4, 1, 2)
        hop = pair.call("radio_hop_index", 0x1E21A86, frame, result=True)
        require(hop == (index+1) % 3, "Adaptive hopping owner")
        for phase in (0, 1, 2, 255):
            pair.call("radio_frame_select", 0x1E241BC, frame, phase)
            for i in range(16):
                entry, = pair.factory.read(EXCHANGE+i*2, "H")
                require(entry & 0x7ff == frame-EXCHANGE, "Exchange address")
                require(bool(entry & 4096) == (phase == 1-i%2), "Even/odd mask")
            pair.call("radio_frame_phase", 0x1E22664, frame, 2)
        for cpu in pair.both:
            cpu.reads[CLOCK] = [100, 101, 102, 103, 104]
        pair.call("radio_frame_release", 0x1E21AC0, frame)
        require(not pair.factory.reads[CLOCK], "Frames must wait until after slot three")
        require(pair.factory.read(HOP+hop, "B") == (0,), "Hopping assignment retained")
    require(pair.factory.read(ALLOCATED, "B") == (0,), "Frame leaked")
    # The last aligned offset fits on the first read. At 2048 the base
    # must be sampled again. Slot programming always uses 16 fresh reads.
    bases = [EXCHANGE+4*i for i in range(16)]
    for checks in ([FRAMES], [FRAMES-2044], [FRAMES-2048, FRAMES-2044]):
        for cpu in pair.both:
            cpu.reads[BASE] = [*checks, *bases]
        pair.call("radio_frame_select", 0x1E241BC, FRAMES, 0)
        require(not pair.factory.reads[BASE], "Schedule base sampling")
        for word, base in zip(pair.factory.read(EXCHANGE, "16H"), bases):
            require(word & 0x7ff == FRAMES-base, "Schedule slot offset")

    class InvalidFrame(Exception):
        pass

    def reject(*args):
        raise InvalidFrame

    for cpu in pair.both:
        cpu.hook(cpu.symbols.get("cpu_assert_debug", 0x1E003AC), reject)
    for frame, samples in ((FRAMES, [FRAMES-2048]*2), (EXCHANGE+908, [EXCHANGE])):
        for cpu in pair.both:
            cpu.reads[BASE] = samples.copy()
            try:
                cpu.call(cpu.symbols.get("radio_frame_select", 0x1E241BC), frame, 0)
            except InvalidFrame:
                require(not cpu.reads[BASE], "Frame range check")
            else:
                raise AssertionError("Accepted invalid frame")
        pair.check("Invalid exchange frame")
    return pair.results()


def compare_receive(elf, app):
    pair = setup(elf, app)
    for index in (0, 1):
        frame = FRAMES+index*180
        for cpu in pair.both:
            cpu.write(LINK+8, "B", index)
            cpu.write(LINK+228, "I", frame)
            cpu.store(frame, b"\xff"*180)
        for bank in (0, 1):
            for enabled in (0, 1, 2, 255, 0):
                pair.call("radio_link_enable", 0x1E22634, frame, bank, enabled)
                control, = pair.factory.read(frame+32+2*bank, "H")
                require(bool(control & 0x4000) == bool(enabled), "Receive link enable")
            pair.call("radio_rx_pointer", 0x1E21B20, frame, bank, 0)
            require(pair.factory.read(frame+28+bank*2, "H") == (0x8000,), "Empty RX")
            pair.call("radio_prepare_rx", 0x1E23F6C, LINK, bank)
            offset = 908 + 2048*index + 1024*bank
            for field in (28, 80):
                require(pair.factory.read(frame+field+2*bank, "H") == (offset,), "DMA and LMP bank")
            require(pair.factory.read(LINK+92+4*bank, "I") == (EXCHANGE+offset,), "CPU RX buffer")
    return pair.results()


def compare_coexistence(elf, app):
    pair = setup(elf, app)
    pair.windows += ((RADIOS, 596),)
    for bit in (0, 2, 9, 12, 15):
        for setting in (1, 0, 2, 0):
            pair.call("radio_schedule_bit", 0x1E219C8, bit, setting)
    # The BR23 slot interface accepts an integer enable. An outstanding
    # LE reservation defers the phase update even when Classic is active.
    for cpu in pair.both:
        cpu.write(FLAGS, "B", 2)
        cpu.write(PHASE, "B", 1)
    before = pair.factory.load(EXCHANGE, 32)
    pair.call("radio_schedule_enable", 0x1E21A08, 2)
    require(pair.factory.read(FLAGS, "B") == (3,) and pair.factory.load(EXCHANGE, 32) == before,
            "LE reservation preserves the slot mask")
    for phase in (0, 1, 2):
        for active in (0, 1):
            for timer in (0, 3):
                for cpu in pair.both:
                    cpu.write(PHASE, "B", phase)
                    cpu.write(TIMER, "B", timer)
                    cpu.write(FLAGS, "B", 0)
                    cpu.write(RADIOS+591, "B", 0x40)
                    cpu.write(0xF1E0, "H", 0x8048)
                    cpu.write(0xF1F0, "I", RADIOS)
                pair.call("radio_schedule_enable", 0x1E21A08, active)
                for blocked in (1, 1, 0, 0):
                    for cpu in pair.both:
                        cpu.write(TIMER-4, "B", blocked)
                    pair.call("radio_coexistence", 0x1E25A98, 0)
                    require(pair.factory.read(FLAGS, "B") == (active | blocked << 1,), "LE priority")
                    if blocked:
                        require(pair.factory.regs[SLOTS+4+4*timer] == 6, "Coexistence retry")
                require(pair.factory.read(TIMER, "B") == (0,), "Released coexistence timer")
    return pair.results()


def compare_link_control(elf, app):
    pair = setup(elf, app)
    rng = random.Random(0x2217e)
    for frame in (FRAMES, FRAMES+180, FRAMES+360):
        for cpu in pair.both:
            cpu.store(frame, bytes([0x55])*180)
        for i in range(16):
            key = rng.randbytes(16)
            for cpu in pair.both:
                cpu.store(LINK+i, key)
                cpu.write(CONFIG+16, "h", -2048+i*273)
            pair.call("radio_frame_calibrate", 0x1E2217E, frame)
            pair.call("radio_frame_key", 0x1E221AA, frame, LINK+i)
            require(pair.factory.load(frame+60, 16) == key, "Unaligned input to frame key")
            rx, tx = i & 1, (i >> 1) & 1
            pair.call("radio_frame_encryption", 0x1E221C8, frame, rx, tx)
            bits = 0x5555 | (rx << 15) | (tx << 7)
            require(pair.factory.read(frame+32, "HH") == (bits, bits), "Both control words")
            pair.call("radio_frame_edr", 0x1E2219A, frame, i & 1)
    for mask in range(16):
        for cpu in pair.both:
            cpu.write(STATE, "II", STATE, STATE)
        for i in range(2):
            link = LINK + 280*i
            for cpu in pair.both:
                cpu.write(link+39, "B", 4 if mask & (4 << i) else 0)
                cpu.write(link+228, "I", FRAMES + 180*i if mask & (1 << i) else 0)
            pair.call("list_add_tail", 0x1E0E274, link, STATE)
        value = pair.call("radio_multiple_links", 0x1E221F2, result=True)
        require(value == (mask == 3), "TWS and inactive links excluded")
    return pair.results()
