"""Cold-start calibration through the BR23 measurement and sample DMA ports."""

import struct
from binascii import crc_hqx
from collections import Counter

from addresses import at, size
from machine import require
from test_diff_radio_pll import CONFIG, MODEM, TRIM, WINDOWS, CalibrationPort, RadioPair

CAPTURE, DESTINATION = 0x1CFCB4, 0x1CFCB8
CALIBRATION = 0x1CFDC0
TX, RX = CALIBRATION+12, CALIBRATION+24
RX_AMPLITUDE_READS = (180-64) * (10+1)


def signed(value, bits):
    shift = 1 << (bits-1)
    return (value & (shift*2-1)) - (shift*2 if value & shift else 0)


class MeasurementHardware:
    """I/Q conversion and DMA shared by isolated tests and scheduled boot."""

    tx_i, tx_q = -61, 62
    tx_amplitude, tx_phase = 32, -1
    rx_amplitude, rx_phase = 85, 1
    wrapped_phase = False
    settling_noise = False
    levels = ((45, 28, 17, 5, 0), (1,))

    def __init__(self, **options):
        super().__init__(**options)
        self.regs.update(dict.fromkeys(range(CALIBRATION, RX+12, 4), 0))
        self.measurement_busy = Counter()
        self.readings = Counter()
        self.captures = Counter()
        self.target = None

    def capture(self, channel):
        require(channel in (0, 1) and self.target, "ADC destination")
        sample = self.captures[channel]
        if not any(self.captures.values()):
            require(not any(self.load(self.target, 256)), "Capture buffer not cleared")
        self.captures[channel] += 1
        if not channel:
            sample = max(0, sample-10)
        signal = self.levels[channel]
        level = signal[min(sample, len(signal)-1)]
        data = struct.pack("<hh", level, level+1)
        # An outlier in the first word must not affect the offset.
        self.store(self.target, bytes.fromhex("0080ff7f")+data*63)
        self.measurement_busy[CAPTURE] = 1

    def reading(self, port, component):
        n = self.readings[port, component]
        self.readings[port, component] += 1
        if port == RX:
            setting = self.regs[MODEM+20]
            i = (setting & 255) - self.rx_amplitude
            q = signed(setting >> 8, 8) - self.rx_phase
            i = i*8 + n % 5 - 2
            q = q*4 + (n % 3 - 1 if n >= RX_AMPLITUDE_READS else 0)
            if self.settling_noise:
                if n < RX_AMPLITUDE_READS:
                    # The ten settling pairs favor 175. Only the final
                    # pair favors the requested amplitude.
                    if n % 11 != 10:
                        i, q = ((setting & 255) - 175)*100, 0
                else:
                    # Zero mean over ten pairs. Sampling the last pair
                    # alone would move the minimum one phase step down.
                    sample = (n - RX_AMPLITUDE_READS) % 10
                    q = (signed(setting >> 8, 8) - self.rx_phase)*8 + (9 if sample == 9 else -1)
            if self.wrapped_phase and n >= RX_AMPLITUDE_READS:
                # The energy of ten samples sums to 2**32 - 10. Signed division
                # yields -1, which ties the initial unsigned minimum on every step.
                samples = (-32768, -32768, -32768, 32767, 255, 22, 4, 0, 0, 0)
                i, q = samples[(n - RX_AMPLITUDE_READS) % len(samples)], 0
        elif self.regs[CALIBRATION+8] & 63 == 0x20:
            setting = self.regs[MODEM+8]
            i = signed(setting, 10) - self.tx_i
            q = signed(setting >> 10, 10) - self.tx_q
        else:
            setting = self.regs[MODEM+16]
            i = (setting & 255) - self.tx_amplitude
            q = signed(setting >> 16, 8) - self.tx_phase
        value = (i, q)[component]
        return 0xa500005a | ((value & 65535) << 8)

    def mmio(self, address, width, write, value):
        if address not in (CAPTURE, DESTINATION) and not CALIBRATION <= address < RX+12:
            return super().mmio(address, width, write, value)
        require(width == 4, "Calibration port width")
        if address == DESTINATION:
            require(write and value % 4 == 0 and
                    self.cpu.get_reg("sp") <= value <= self.stack_top()-256, "Live DMA buffer")
            self.target = value
            # The two compilers can lay out their stack frames differently.
            self.accesses.append((address, write, "samples"))
            return
        if write:
            if address == CAPTURE:
                require(value >> 16 == 64, "DMA length")
                self.capture(value & 65535)
            if address == CALIBRATION:
                self.measurement_busy[TX] = self.measurement_busy[RX] = 1
            self.regs[address] = value
        elif address in (TX, RX, CAPTURE):
            value = 1 << 26 if self.measurement_busy[address] else 0
            self.measurement_busy[address] = 0
        elif address > TX:
            port = RX if address > RX else TX
            value = self.reading(port, (address-port)//4-1)
        else:
            value = self.regs[address]
        self.accesses.append((address, write, value))
        return value


class MeasuringPort(MeasurementHardware, CalibrationPort):
    def __init__(self, **options):
        super().__init__(**options)
        self.tx_steps = []
        self.rx_steps = []
        self.capture_steps = []

    def reading(self, port, component):
        if not component:
            steps = self.tx_steps if port == TX else self.rx_steps
            steps.append(self.cpu.steps)
        return super().reading(port, component)

    def capture(self, channel):
        self.capture_steps.append(self.cpu.steps)
        super().capture(channel)

    def stack_top(self):
        return self.call_stack

    def read_record(self, key, dst, size, unused):
        if key == 93 and self.missing:
            self.check_record(key, dst, size)
            self.events.append(("missing", key, size))
            return 0xffffffff
        return super().read_record(key, dst, size, unused)


def intervals(steps):
    return [b-a for a, b in zip(steps, steps[1:])]


def test_radio_measure(elf, app):
    counts, visited = Counter(), set()
    # The isolated startup saves 13 words, then reserves 65 for ADC capture.
    # Pre-fill that area so both the 64-word clear and its limit are observable.
    capture_frame = 4 * (13 + 65)
    sweeps = ((30, -30), (32, -1), (33, 1), (63, 10), (64, 15), (89, 29), (55, 0), (72, 3))
    for index, (gain, phase) in enumerate(sweeps):
        stuck = index == 6
        i = index % 6
        windows = (*WINDOWS, (CONFIG, size("RadioConfig")), (TRIM, size("radio_trim")),
                   (at("hci_info"), size("hci_info")))
        pair = RadioPair(elf, app, windows, MeasuringPort)
        for cpu in pair.both:
            cpu.store(cpu.call_stack-capture_frame, b"\xa5"*260)
            cpu.store(cpu.frame+6, b"\xa5"*22)
            cpu.write(at("radio_config", "cycles_per_us"), "B", 1)
            cpu.store(at("radio_config", "bank_limit"), b"\xff"*32)
            cpu.records[110] = bytes(6)
            cpu.records[93] = b"\xff"*20
            cpu.missing = i & 1
            cpu.wrapped_phase = index == 7
            cpu.settling_noise = index == 2
            cpu.tx_i, cpu.tx_q = -100+39*i, 99-37*i
            cpu.tx_amplitude, cpu.tx_phase = gain, phase
            cpu.rx_amplitude, cpu.rx_phase = 65+20*i, min(29, -phase)
            cpu.levels = ((45, 28, 17, 5, 0), (1,)) if i & 1 else ((-49, -31, -20, 5), (-12, -1))
            if index == 4:
                # Filtered I levels are -40, -7, +21. The last crosses
                # zero, then the first Q reading (-61) crosses it again.
                cpu.levels = ((-24, -5, 12), (-36,))
            elif index == 5:
                # Magnitudes of five stop both sweeps, with a tie on Q.
                cpu.levels = ((3,), (-4,))
            elif stuck:
                cpu.levels = ((80,), (0,))
        pair.call("radio_start", budget=9000000)
        for cpu in pair.both:
            require(cpu.load(cpu.frame+26, 2) == b"\xa5"*2, "Unused trim buffer tail")
            require(cpu.target == cpu.call_stack-capture_frame, "ADC capture frame")
            require(cpu.load(cpu.target+256, 4) == b"\xa5"*4, "ADC spare word untouched")
        factory = pair.factory
        if stuck:
            require(factory.captures[0] == 10+2002, "Receive trim retry limit")
        data = factory.records[93]
        request = "missing" if factory.missing else "read"
        require(factory.events == [("read", 110, 6), (request, 93, 20), ("write", 93, data)],
                "Read and replace the 20-byte RF record")
        require(data == factory.load(TRIM, 20), "Fresh trim storage")
        crc, tx_i, tx_q, pu1, pu2, ps3, rx_i, rx_q, rx_pu, rx_ps = struct.unpack("<H9h", data)
        require(crc == crc_hqx(data[2:], 0), "Trim CRC")
        require((tx_i, tx_q, ps3) == (factory.tx_i, factory.tx_q, phase), "Transmit corrections")
        # Four 200-point DC sweeps, alternating Q and I. Committing
        # the winning offset adds a longer interval between passes.
        for cpu in pair.both:
            first = [52]*199 + [66] + [51]*199
            require(intervals(cpu.tx_steps[:800]) == first + [67] + first,
                    "Transmit DC sampling intervals")
            # Include the transition from DC to amplitude. The separate
            # amplitude-to-phase handoff remains one instruction longer.
            require(intervals(cpu.tx_steps[799:860]) == [395] + [32]*59,
                    "Transmit amplitude sampling intervals")
            require(intervals(cpu.tx_steps[860:]) == [36]*59,
                    "Transmit phase sampling intervals")
        require(intervals(factory.rx_steps) == intervals(pair.rebuilt.rx_steps),
                "Receive I/Q sampling intervals")
        require(intervals(factory.capture_steps) == intervals(pair.rebuilt.capture_steps),
                "Receive DC capture intervals")
        require((pu1, pu2) == (60 if gain <= 32 else 120, 120), "Transmit ratio")
        if index == 4:
            require(factory.captures == {0: 13, 1: 1}, "First Q conversion uses the last I level")
            require((rx_i, rx_q) == (4, 7), "Back up one step after an overshoot")
        elif index == 5:
            require((rx_i, rx_q) == (0, 1), "Keep the new code on a tie")
        elif stuck:
            require((rx_i, rx_q) == (2002*8, 1), "Record the counter even after clearing the port")
        expected_phase = factory.rx_amplitude if factory.wrapped_phase else factory.rx_phase
        require((rx_pu, rx_ps) == (factory.rx_amplitude, expected_phase),
                f"Receive corrections {i} {rx_pu} {rx_ps}")
        require(factory.readings[TX, 0] == 920 and factory.readings[RX, 0] == 1876,
                "Calibration sweeps")
        counts += pair.counts
        visited.update(factory.coverage())
    return counts, visited
