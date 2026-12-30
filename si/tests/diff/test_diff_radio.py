"""Shared BR/EDR and LE radio settings, including the second btif slot."""

from binascii import crc_hqx

from addresses import at, size
from machine import require
from records import Records
from storage import Storage
from test_diff_kernel import KernelPair

CONFIG = at("radio_config")


class Calibration(Records, Storage):
    read_size = 6
    offset_updates = None
    reading_offset = False

    def read_record(self, key, dst, size, arg):
        super().read_record(key, dst, size, arg)
        self.reading_offset = key == 110 and self.offset_updates is not None
        return self.read_size if key == 110 else size

    def run(self, count):
        # Capture the order of updates between the two configuration reads.
        # An out-of-range correction is visible before the driver clears it.
        if not self.reading_offset:
            return super().run(count)
        ran = super().run(1)
        state = self.read(at("radio_config", "oscillator_offset"), "hB")
        if not self.offset_updates or state != self.offset_updates[-1]:
            self.offset_updates.append(state)
        return ran


def test_app_chip_set_osc_cap(elf, app):
    # Cold boot would hide a stray zero written beside the oscillator settings.
    length = size("RadioConfig")
    pair = KernelPair(elf, app, ((CONFIG, length),))
    pair.check("radio defaults at reset")
    for cpu in pair.both:
        cpu.store(CONFIG, b"\xa5"*length)
    pair.call("app_chip_set_osc_cap", result=True)
    # The factory layout has no extra power flag before the two settings.
    require(pair.factory.read(CONFIG + 2, "BB") == (4, 4), "Oscillator load capacitors")
    return pair.results()


def test_radio(elf, app):
    # The PLL tests build their port on Calibration above.
    from test_diff_radio_pll import radio_pair

    pair = radio_pair(elf, app)
    for frequency in (0, 999999, 1000000, 24000000, 48000000, 96000000, 256000000):
        pair.call("radio_set_clock", frequency)
    # The factory setter writes the two constants directly.
    pair.call("bt_set_osc_cap", 4, 4, stage="radio_set_fixed_power")
    pair.call("radio_set_max_power")
    for cpu in pair.both:
        cpu.store(at("radio_config", "bank_limit"), bytes(range(0, 248, 8))+b"\x16")
    for n in (*range(256), 0xFFFFFFFF):
        pair.call("radio_pll_bank", n, result=True)
        if n <= 11 or n >= 255:
            pair.call("radio_tx_power", n, result=True)
            pair.call("radio_tx_settings", n, result=True)

    # Exercise both inline record reads through the actual radio startup.
    # A valid I/Q record keeps the path independent of fresh measurements.
    factory = pair.factory
    for offset in (-32768, -201, -200, -1, 0, 1, 200, 201, 32767, 65537):
        for size, mismatch in ((-1, 0), (5, 0), (6, 1), (6, 0x100), (6, 0)):
            body = offset.to_bytes(4, "little", signed=True)
            record = (crc_hqx(body, 0) ^ mismatch).to_bytes(2, "little")+body
            for cpu in pair.both:
                cpu.read_size = size
                cpu.offset_updates = []
                cpu.records[110] = record
                cpu.records[93] = bytes(20)
                cpu.store(at("radio_config", "bank_limit"), b"\xff"*32)
                cpu.write(at("radio_config", "oscillator_offset"), "hB", 432, 3)
            pair.call("radio_start", budget=400000)
            require(factory.events == [("read", 110, 6), ("read", 93, 20)], "Calibration records")
            valid = size == 6 and not mismatch
            narrowed = int.from_bytes(body[:2], "little", signed=True)
            expected = narrowed if valid and abs(narrowed) <= 200 else 0
            updates = [(0, 0)]
            if valid:
                if narrowed:
                    updates.append((narrowed, 0))
                updates.append((narrowed, 1))
                if narrowed != expected:
                    updates.append((0, 1))
            for cpu in pair.both:
                require(cpu.offset_updates == updates,
                        f"Oscillator restore: {cpu.offset_updates} != {updates}")
            state = factory.read(at("radio_config", "oscillator_offset"), "hB")
            require(state == (expected, int(valid)), "Offset and flag")
            pair.call("radio_calibrated", result=True)
            for delta in (1, -3, 32767, -32768):
                pair.call("radio_adjust_offset", delta & 0xFFFFFFFF)
                pair.call("radio_save_offset")
                if valid:
                    require(not factory.events, "Stored calibration changed")
                else:
                    correction, = factory.read(at("radio_config", "oscillator_offset"), "h")
                    data = correction.to_bytes(4, "little", signed=True)
                    value = crc_hqx(data, 0).to_bytes(2, "little")+data
                    require(factory.events == [("write", 110, value)], "Signed calibration record")
    return pair.results()
