"""BR/EDR hardware frames and coexistence with an imminent LE event."""

import random

from addresses import at, field, size
from baseband import LINK, radio_value
from machine import require
from test_diff_classic_clock import CLOCK, SLOTS, STATE, ClassicPort, WINDOWS
from test_diff_le import RADIOS, LePair

EXCHANGE = at("classic_exchange")
FRAMES = at("classic_exchange", "frames")
BASE = 0x1CFC44
TRIM = 0x1E1920
FLAGS = at("schedule_flags")
ACTIVE_SLOTS = at("le_controller", "active_slots")
TIMER = at("coexistence_timer")
HOP = at("classic_exchange", "hopping")
PHASE = at("classic_exchange", "phase")
ALLOCATED = at("classic_exchange", "allocated")


def radio_frame(path, index=0):
    """A field of one of the three frames that the radio reads."""
    return at("classic_exchange", f"frames[{index}].{path}")


class ExchangePort(ClassicPort):
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update({BASE: self.at(EXCHANGE), TRIM: 0})

    def mmio(self, address, width, write, value):
        if address not in (BASE, TRIM, CLOCK):
            return super().mmio(address, width, write, value)
        require(not write and width == 4, "Exchange register width")
        if self.reads.get(address):
            value = self.reads[address].pop(0)
            self.accesses.append((address, write, value))
            return self.at(value)
        value = self.regs[address]
        self.accesses.append((address, write, radio_value(self, address, value)))
        return value


def setup(elf, app):
    return LePair(elf, app, (*WINDOWS, (EXCHANGE, 5128), (FLAGS, size("schedule_flags")),
                             (ACTIVE_SLOTS, 4), (TIMER, size("coexistence_timer"))), ExchangePort)


def test_exchange(elf, app):
    pair = setup(elf, app)
    for cpu in pair.both:
        cpu.store(EXCHANGE, random.Random(0x21888).randbytes(5128))
        cpu.write(ALLOCATED, "B", 0)
    for value in (0, 1, 0x7fff, 0xFFFF):
        for cpu in pair.both:
            cpu.regs[TRIM] = 0xFFF80000 | value << 13
        trim = pair.call("radio_read_trim", result=True)
        require(trim == value & 63, "Analog trim")
    unused = pair.factory.load(at("classic_exchange", "frequencies[0][79]"), 1)
    for zero_based in range(256):
        pair.call("radio_fill_channels", zero_based)
        offset = 0 if zero_based else 2
        order = (*range(0, 80, 2), *range(1, 79, 2))
        require(pair.factory.load(at("classic_exchange", "frequencies"), 79) ==
                bytes(i+offset for i in order), "RF channels")
        require(pair.factory.load(at("classic_exchange", "frequencies[0][79]"), 1) == unused,
                "RF channel table padding")
    clocks = at("classic_exchange", "last_clock")
    pending = list(pair.factory.read(clocks, "III"))
    for index, offset in enumerate((-200, 0, 200)):
        for cpu in pair.both:
            cpu.write(at("radio_config", "oscillator_offset"), "h", offset)
        frame = pair.call("radio_frame_alloc", result=True)
        require(frame == FRAMES+index*size("RadioFrame"), "Frame reservation")
        pending[index] = 0
        require(pair.factory.read(clocks, "III") == tuple(pending), "Reset only this frame's clock")
        require(pair.factory.read(frame + field("RadioFrame.link_control"), "HHHH") ==
                (0x4010, 0x4010, 0x6007, 0x6007),
                "Both ACL banks start with matching control and headers")
        require(pair.factory.read(frame + field("RadioFrame.esco_rx_status"), "HH") == (0x83, 0x83),
                "Both eSCO status words")
        require(pair.factory.read(frame + field("RadioFrame.primary.rx_gain"), "I") == (15,),
                "Initial gain")
        for level in (0, 2, 9, 15, 255):
            pair.call("radio_frame_power", frame, level)
        for rssi in (0, 799, 800, 1099, 1100, 1101, 65535):
            for initial in (0, 1, 5, 14, 15, 127, 128, 255):
                for cpu in pair.both:
                    cpu.write(frame + field("RadioFrame.primary.rssi[1]"), "H", rssi)
                pair.call("radio_gain", frame, 0, initial)
                pair.call("radio_gain", frame, 1, 0)
                level = min(15, initial) if initial < 128 else 0
                expected = min(15, max(0, level + (rssi < 800) - (rssi > 1100)))
                require(pair.factory.read(frame + field("RadioFrame.primary.rx_gain"), "I") ==
                        (expected,), "Gain limits")
    require(pair.call("radio_frame_alloc", result=True) == 0, "Frame capacity")
    for index in range(3):
        frame = FRAMES+180*index
        for cpu in pair.both:
            cpu.write(HOP, "BBB", 4, 1, 2)
        hop = pair.call("radio_hop_index", frame, result=True)
        require(hop == (index+1) % 3, "Adaptive hopping owner")
        for phase in (0, 1, 2, 255):
            pair.call("radio_frame_select", frame, phase)
            for i in range(16):
                entry, = pair.factory.read(EXCHANGE+i*2, "H")
                require(entry & 0x7ff == frame-EXCHANGE, "Exchange address")
                require(bool(entry & 4096) == (phase == 1-i%2), "Even/odd mask")
            pair.call("radio_frame_phase", frame, 2)
        for cpu in pair.both:
            cpu.reads[CLOCK] = [100, 101, 102, 103, 104]
        pair.call("radio_frame_release", frame)
        require(not pair.factory.reads[CLOCK], "Frames must wait until after slot three")
        require(pair.factory.read(HOP+hop, "B") == (0,), "Hopping assignment retained")
    require(pair.factory.read(ALLOCATED, "B") == (0,), "Frame leaked")
    # The last aligned offset fits on the first read. At 2048 the base
    # must be sampled again. Slot programming always uses 16 fresh reads.
    bases = [EXCHANGE+4*i for i in range(16)]
    for checks in ([FRAMES], [FRAMES-2044], [FRAMES-2048, FRAMES-2044]):
        for cpu in pair.both:
            cpu.reads[BASE] = [*checks, *bases]
        pair.call("radio_frame_select", FRAMES, 0)
        require(not pair.factory.reads[BASE], "Schedule base sampling")
        for word, base in zip(pair.factory.read(EXCHANGE, "16H"), bases):
            require(word & 0x7ff == FRAMES-base, "Schedule slot offset")

    class InvalidFrame(Exception):
        pass

    def reject(*args):
        raise InvalidFrame

    for cpu in pair.both:
        cpu.hook(cpu.symbols["cpu_assert_debug"], reject)
    for frame, samples in ((FRAMES, [FRAMES-2048]*2), (at("classic_exchange", "rx"), [EXCHANGE])):
        for cpu in pair.both:
            cpu.reads[BASE] = samples.copy()
            try:
                cpu.call(cpu.symbols["radio_frame_select"], frame, 0)
            except InvalidFrame:
                require(not cpu.reads[BASE], "Frame range check")
            else:
                raise AssertionError("Accepted invalid frame")
        pair.check("Invalid exchange frame")
    return pair.results()


def test_receive(elf, app):
    pair = setup(elf, app)
    for index in (0, 1):
        frame = at("classic_exchange", f"frames[{index}]")
        for cpu in pair.both:
            cpu.write(LINK + field("RadioLink.index"), "B", index)
            cpu.write(LINK + field("RadioLink.frame"), "I", frame)
            cpu.store(frame, b"\xff"*180)
        for bank in (0, 1):
            for enabled in (0, 1, 2, 255, 0):
                pair.call("radio_link_enable", frame, bank, enabled)
                control, = pair.factory.read(radio_frame(f"link_control[{bank}]", index), "H")
                require(bool(control & 0x4000) == bool(enabled), "Receive link enable")
            pair.call("radio_rx_pointer", frame, bank, 0)
            require(pair.factory.read(radio_frame(f"rx_pointer[{bank}]", index), "H") ==
                    (0x8000,), "Empty RX")
            pair.call("radio_prepare_rx", LINK, bank)
            offset = field(f"ClassicExchange.rx[{index}]") + 1024*bank
            for name in ("rx_pointer", "lmp_rx_pointer"):
                require(pair.factory.read(radio_frame(f"{name}[{bank}]", index), "H") ==
                        (offset,), "DMA and LMP bank")
            require(pair.factory.read(LINK + field(f"RadioLink.rx_buffer[{bank}]"), "I") ==
                    (EXCHANGE+offset,), "CPU RX buffer")
    return pair.results()


def test_coexistence(elf, app):
    pair = setup(elf, app)
    pair.windows += ((RADIOS, 596),)
    for bit in (0, 2, 9, 12, 15):
        for setting in (1, 0, 2, 0):
            pair.call("radio_schedule_bit", bit, setting)
    # The BR23 slot interface accepts an integer enable. An outstanding
    # LE reservation defers the phase update even when Classic is active.
    for cpu in pair.both:
        cpu.write(FLAGS, "B", 2)
        cpu.write(PHASE, "B", 1)
    before = pair.factory.load(EXCHANGE, 32)
    pair.call("radio_schedule_enable", 2)
    require(pair.factory.read(FLAGS, "B") == (3,) and pair.factory.load(EXCHANGE, 32) == before,
            "LE reservation preserves the slot mask")
    for phase in (0, 1, 2):
        for active in (0, 1):
            for timer in (0, 3):
                for cpu in pair.both:
                    cpu.write(PHASE, "B", phase)
                    cpu.write(TIMER, "B", timer)
                    cpu.write(FLAGS, "B", 0)
                    cpu.write(at("le_controller", "exchange.radios[0].priority"), "B", 0x40)
                    cpu.write(at("le_controller"), "H", 0x8048)
                    cpu.write(at("le_controller", "exchange.slots"), "I", RADIOS)
                pair.call("radio_schedule_enable", active)
                for blocked in (1, 1, 0, 0):
                    for cpu in pair.both:
                        cpu.write(ACTIVE_SLOTS, "B", blocked)
                    pair.call("radio_coexistence", 0)
                    require(pair.factory.read(FLAGS, "B") == (active | blocked << 1,),
                            "LE priority")
                    if blocked:
                        require(pair.factory.regs[SLOTS+4+4*timer] == 6, "Coexistence retry")
                require(pair.factory.read(TIMER, "B") == (0,), "Released coexistence timer")
    return pair.results()


def test_link_control(elf, app):
    pair = setup(elf, app)
    rng = random.Random(0x2217e)
    for frame in (at("classic_exchange", f"frames[{index}]") for index in range(3)):
        for cpu in pair.both:
            cpu.store(frame, bytes([0x55])*180)
        for i in range(16):
            key = rng.randbytes(16)
            for cpu in pair.both:
                cpu.store(LINK+i, key)
                cpu.write(at("radio_config", "oscillator_offset"), "h", -2048+i*273)
            pair.call("radio_frame_calibrate", frame)
            pair.call("radio_frame_key", frame, LINK+i)
            require(pair.factory.load(frame + field("RadioFrame.key"), 16) == key,
                    "Unaligned input to frame key")
            rx, tx = i & 1, (i >> 1) & 1
            pair.call("radio_frame_encryption", frame, rx, tx)
            bits = 0x5555 | (rx << 15) | (tx << 7)
            require(pair.factory.read(frame + field("RadioFrame.link_control"), "HH") ==
                    (bits, bits), "Both control words")
            pair.call("radio_frame_edr", frame, i & 1)
    for mask in range(16):
        for cpu in pair.both:
            cpu.write(STATE, "II", STATE, STATE)
        for i in range(2):
            link = LINK + 280*i
            for cpu in pair.both:
                cpu.write(link + field("RadioLink.link_flags"), "B", 4 if mask & (4 << i) else 0)
                cpu.write(link + field("RadioLink.frame"), "I",
                          at("classic_exchange", f"frames[{i}]") if mask & (1 << i) else 0)
            pair.call("list_add_tail", link, STATE)
        value = pair.call("radio_multiple_links", result=True)
        require(value == (mask == 3), "TWS and inactive links excluded")
    return pair.results()
