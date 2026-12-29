"""BR23 channel dividers, carrier mode and analog I/Q correction."""

import random
from binascii import crc_hqx

from addresses import at, size
from baseband import oscillator_caps, radio_value
from machine import require
from test_diff_radio import CONFIG, Calibration
from test_diff_storage import WINDOWS, StoragePair

MODEM, ANALOG, BASE = 0x1CFC00, 0x1E1900, 0x1CFC88
AGC, GAIN_PROGRAM = 0x1CFD80, at("gain_program")
TRIM = at("radio_trim")
PLL = at("radio_config", "pll")
PORTS = (*range(MODEM, MODEM+44, 4), *range(ANALOG, ANALOG+124, 4), BASE,
         0x1CFC48, 0x1CFC98, 0x1CFC9C, 0x1CFCA0, 0x1E0010, 0x1F1800, 0x1C0000,
         0x1CFC40, 0x1CFC50, 0x1CFC78, 0x1CFC7C, 0x1E5008, *range(AGC, AGC+32, 4))


class RadioHardware:
    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys(PORTS, 0))
        self.accesses = []
        self.gain_reset = self.gain_control = None
        self.gain_words = []
        self.gain_steps = []
        self.bank_steps = []
        self.power_accesses = []
        self.group = 3
        self.lock_offset = 0
        self.lock_sample = None
        self.probes = []
        self.slope = 1

    def lock_status(self):
        bank = self.regs[ANALOG+44] >> 22 & 127
        frequency = self.regs[ANALOG+48] & 255
        first, = self.read(at("radio_config", "first_bank"), "B")
        if first == 255:
            sample = len(self.probes) % 3
            self.probes.append(bank)
            if self.group is None:
                # With no transition within a group, the first group wins
                # even when the lock status changes between groups.
                return (bank >> 4) & 3 if self.slope is None else self.slope
            if bank != self.group*16 + self.lock_offset:
                return 0
            return int(self.lock_sample in (None, sample))
        if self.slope is None:
            return 0
        if self.slope == 3:
            return 2
        distance = frequency - 74 - ((first-bank) & 127) * self.slope
        if distance < 0:
            return 2
        if distance >= self.slope:
            return 1
        return 3 if distance else 0

    def mmio(self, address, width, write, value):
        if address not in PORTS:
            return super().mmio(address, width, write, value)
        require(width == 4, f"Radio port {address:#x}")
        if address == ANALOG+32:
            self.power_accesses.append((write, self.cpu.pc, value if write else self.regs[address]))
        if write:
            self.regs[address] = value
            if address == ANALOG+44:
                self.bank_steps.append(self.cpu.steps)
            elif address == AGC+24:
                require(value == 0, "AGC program starts at address zero")
                self.gain_reset = self.cpu.steps
                self.gain_control = None
                self.gain_words.clear()
                self.gain_steps.clear()
            elif address == AGC and self.gain_control is None:
                self.gain_control = self.cpu.steps
            elif address == AGC+28:
                require(self.regs[MODEM+80] & 0x40, "AGC RAM write with gate closed")
                self.gain_words.append(value)
                self.gain_steps.append(self.cpu.steps)
        elif address == ANALOG+120:
            value = self.lock_status() << 1
        else:
            value = self.regs[address]
        self.accesses.append((address, write, radio_value(self, address, value)))
        return value


class RadioPort(RadioHardware, Calibration):
    pass


class RadioPair(StoragePair):
    def check(self, name):
        before, after = (cpu.accesses for cpu in self.both)
        if before != after:
            i = next((i for i, (a, b) in enumerate(zip(before, after)) if a != b),
                     min(len(before), len(after)))
            raise AssertionError(f"{name} radio access {i}: {before[i:i+2]} != {after[i:i+2]}")
        before.clear()
        after.clear()
        super().check(name)


def check_pace(original, rebuilt, name):
    """The analog part settles between accesses, also where no delay is explicit.

    Our code can differ from the factory code in length, but not run much faster.
    """
    require(len(original) == len(rebuilt), f"{name}: count")
    for index in range(1, len(original)):
        expected, actual = (steps[index] - steps[index-1] for steps in (original, rebuilt))
        require(actual >= 0.9*expected, f"{name} {index}: {actual} steps after {expected}")


def radio_pair(elf, app):
    return RadioPair(elf, app, (*WINDOWS, (CONFIG, size("RadioConfig")),
                                (TRIM, size("radio_trim"))), RadioPort)


def test_radio_pll(elf, app):
    pair = radio_pair(elf, app)
    rng = random.Random(0x1E16D0C)
    for _ in range(32):
        trim = rng.randbytes(20)
        limits = bytes(sorted(rng.sample(range(50, 220), 31)))+bytes([rng.randrange(32)])
        registers = {address: rng.getrandbits(32) for address in PORTS}
        for cpu in pair.both:
            cpu.store(at("radio_config", "bank_limit"), limits)
            cpu.store(TRIM, trim)
            cpu.regs.update(registers)
        pair.call("radio_apply_trim")
        pair.call("radio_pll_start", budget=100000)
        original = pair.factory.load(PLL, 81*12)
        for cpu in pair.both:
            require(cpu.regs[BASE] == cpu.at(PLL), "Channel table base")
        for i in range(81):
            control, divider, settle = pair.factory.read(PLL+12*i, "III")
            half_step = 6 <= i % 24 < 18
            require(control & 0x600 == 0x200 | (half_step << 10) and settle == 150,
                    "Half-step divider range")
            actual = divider / 2**20 + half_step * 0.5
            require(abs(actual - (100+(i+0.5)/24)) < 1/2**20, "Normal channel divider")
        normal = pair.factory.regs[MODEM+8]
        tx_i = int.from_bytes(trim[2:4], "little") & 0x3ff
        tx_q = int.from_bytes(trim[4:6], "little") & 0x3ff
        require(normal & 0xfffff == tx_i | tx_q << 10, "Two ten-bit transmit corrections")
        pair.call("radio_pll_carrier", budget=100000)
        require(pair.factory.regs[MODEM+8] & 0xfffff == 0xe0380, "Single-carrier DC")
        for i in range(81):
            control, divider, settle = pair.factory.read(PLL+12*i, "III")
            require(control & 3 == 0 and settle == 150, "PLL entry")
            require(abs(divider - (100+i/24)*2**20) < 1, "48 MHz divider")
        pair.call("radio_pll_restore", budget=100000)
        require(pair.factory.regs[MODEM+8] == normal, "Restored DC")
        require(pair.factory.load(PLL, 81*12) == original, "Restored PLL")
    return pair.results()


def test_analog(elf, app):
    pair = radio_pair(elf, app)
    rng = random.Random(0x1E16A6A)
    for enabled in (0, 1):
        for bias in (0, 9, 31, 32, 255):
            for ldo in range(5):
                settings = bytes((ldo, bias))+rng.randbytes(3)
                registers = {address: rng.getrandbits(32) for address in PORTS}
                for cpu in pair.both:
                    cpu.store(at("radio_config", "ldo"), settings)
                    cpu.regs.update(registers)
                pair.call("radio_modem_start")
                divider = 0x36000000 | int.from_bytes(settings[2:], "little")
                require(pair.factory.regs[MODEM+32] == divider, "Modem divider byte order")
                pair.call("radio_analog_enable", enabled)
                pair.call("radio_analog_start")
                require(pair.factory.regs[ANALOG+32] & (1 << 26) ==
                        registers[ANALOG+32] & (1 << 26),
                        "Analog retention bit")
                pair.call("radio_rx_trim_start")
                pair.call("radio_test_power", enabled)
    for enabled in (0, 2, 0x100, 0x80000000):
        pair.call("radio_analog_enable", enabled)
        regs = pair.factory.regs
        expected = (0x7ffffffe, 0x67) if enabled else (0, 0x80)
        require((regs[ANALOG+80], regs[ANALOG+84]) == expected, "Full-word analog enable")
    return pair.results()


def test_scan(elf, app):
    pair = radio_pair(elf, app)
    factory = pair.factory
    # Vary the fine sweep independently of which coarse probe fires.
    profiles = ((0, 7, 0), (1, 0, 1), (2, 15, 2), (3, 0, None), (None, 15, None))
    for group in (*range(8), None):
        for slope, offset, sample in profiles:
            for cpu in pair.both:
                cpu.group = group
                # Expose each of the three lock reads in isolation and
                # move the transition between the center and both ends.
                cpu.lock_offset = offset
                cpu.lock_sample = sample
                cpu.probes.clear()
                cpu.bank_steps.clear()
                cpu.slope = slope
                cpu.write(at("radio_config", "cycles_per_us"), "B", slope or 0)
                cpu.store(at("radio_config", "bank_limit"), b"\xff"*32)
                cpu.records[110] = bytes(6)
                cpu.records[93] = bytes(20)
            pair.call("radio_start", budget=400000)
            groups = 8 if group is None else group + 1
            probes = [16*g+offset for g in range(groups) for offset in (7, 0, 15) for _ in range(3)]
            require(factory.probes == probes,
                    "Three lock samples at the center, low and high banks")
            # The sweep writes the initial control word once, then clears
            # and sets the bank for every coarse probe and each fine step.
            writes = 1 + 2 * (3 * groups + 31)
            strobes = [cpu.bank_steps[:writes] for cpu in pair.both]
            require(len(strobes[0]) == writes, "Incomplete PLL bank sweep")
            check_pace(*strobes, "PLL bank strobe")
            # Both saturation paths reach code 167. Only a low indication
            # also moves the lower endpoint away from its initial code 74.
            if slope is None:
                limits = [75] + [122]*30
            elif slope == 3:
                limits = [122] + [168]*30
            else:
                limits = [75+i*slope for i in range(31)]
            require(factory.load(at("radio_config", "bank_limit"), 31) == bytes(limits),
                    "Measured PLL thresholds")
            first, = factory.read(at("radio_config", "first_bank"), "B")
            require(first == (group or 0)*16 + 15, "First bank with a lock transition")
    return pair.results()


def test_start(elf, app):
    pair = radio_pair(elf, app)
    pair.windows += ((at("hci_info"), size("hci_info")),)
    rng = random.Random(0x1E16D90)
    # The two words of each gain entry are streamed low first. The RAM
    # address increases while the table index decreases.
    gain_words = [word for i in reversed(range(64))
                  for word in pair.factory.read(GAIN_PROGRAM+8*i, "II")]
    cap_pairs = [(level, 255-level) for level in (0, 4, 14, 15, 16, 255)]
    cap_pairs.extend(((4, 9), (14, 16), (15, 15), (16, 14)))
    for status in (0, 1):
        for left, right in cap_pairs:
            settings = {address: rng.getrandbits(32) for address in PORTS}
            for cpu in pair.both:
                cpu.regs.update(settings)
                cpu.power_accesses.clear()
                cpu.write(oscillator_caps(cpu), "BB", left, right)
                cpu.write(at("radio_config", "cycles_per_us"), "B", 1)
                cpu.write(at("radio_config", "tx_rx_status"), "B", status)
                cpu.store(at("radio_config", "bank_limit"), b"\xff"*32)
                for key, length in ((93, 20), (110, 6)):
                    body = bytes(range(1, length-1))
                    cpu.records[key] = crc_hqx(body, 0).to_bytes(2, "little")+body
            pair.call("radio_start", budget=400000)
            require(pair.factory.events == [("read", 110, 6), ("read", 93, 20)],
                    "Calibration records")
            require(pair.factory.load(TRIM, 20) == pair.factory.records[93], "Analog trim")
            for cpu in pair.both:
                # Each update is a single PI32 read-modify-write instruction.
                # Compare the boundary, since PCs differ between builds.
                updates = cpu.power_accesses[-4:]
                require(len(updates) == 4, "Oscillator capacitor clear and set")
                for read, write in zip(updates[::2], updates[1::2]):
                    require(not read[0] and write[0] and read[1] == write[1],
                            "Split oscillator capacitor update")
                cleared = updates[0][2] & ~(0xff << 11)
                require(updates[1][2] == cleared, "Clear both oscillator settings together")
                caps = min(15, left) | min(15, right) << 4
                require(updates[3][2] == cleared | (caps << 11), "Oscillator capacitor limits")
                require(cpu.gain_words == gain_words, "AGC RAM program")
                # Each row uses two adjacent PI32 instructions. These
                # strobes repeat every seven instructions for all 64 rows.
                # The first strobe comes eight instructions after the
                # address reset, including the initial loop test.
                steps = [step - cpu.gain_reset for step in cpu.gain_steps]
                require(steps == [8+7*i+word for i in range(64) for word in (0, 1)],
                        "AGC data port strobe spacing")
                require(cpu.gain_control == cpu.gain_steps[-1]+6, "AGC control after final row")
                require(cpu.regs[MODEM+32] >> 30 == 2, "SI modem divider mode")
                require([cpu.regs[AGC+4*i] for i in range(6)] ==
                        [0xf0089, 0x1872e014, 0x1872e055, 0x1872e000, 0, 0],
                        "SI AGC control, threshold, attack, release, limit and offset")
                require(not cpu.regs[MODEM+80] & 0x40 and cpu.regs[MODEM+124] & 1,
                        "AGC gate and modem enable")
    return pair.results()
