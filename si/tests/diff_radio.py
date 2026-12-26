"""Shared BR/EDR and LE radio settings, including the second btif slot."""

from binascii import crc_hqx

from machine import require
from records import Records
from storage import Storage

CONFIG = 0x493C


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
        state = self.read(CONFIG+16, "hB")
        if not self.offset_updates or state != self.offset_updates[-1]:
            self.offset_updates.append(state)
        return ran


def compare(elf, app):
    from diff_radio_pll import radio_pair

    pair = radio_pair(elf, app)
    for frequency in (0, 999999, 1000000, 24000000, 48000000, 96000000, 256000000):
        pair.call("radio_set_clock", 0x1E168E2, frequency)
    pair.call("radio_set_fixed_power", 0x1E1691E)
    pair.call("radio_set_max_power", 0x1E1692C)
    for cpu in pair.both:
        cpu.store(CONFIG+24, bytes(range(0, 248, 8))+b"\x16")
    for n in (*range(256), 0xFFFFFFFF):
        pair.call("radio_pll_bank", 0x1E16BCC, n, result=True)
        if n <= 11 or n >= 255:
            pair.call("radio_tx_power", 0x1E168FA, n, result=True)
            pair.call("radio_tx_settings", 0x1E1690C, n, result=True)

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
                cpu.store(CONFIG+24, b"\xff"*32)
                cpu.write(CONFIG+16, "hB", 432, 3)
            pair.call("radio_start", 0x1E16D90, budget=400000)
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
                require(cpu.offset_updates == updates, f"Oscillator restore: {cpu.offset_updates} != {updates}")
            require(factory.read(CONFIG+16, "hB") == (expected, int(valid)), "Offset and flag")
            pair.call("radio_calibrated", 0x1E169FA, result=True)
            for delta in (1, -3, 32767, -32768):
                pair.call("radio_adjust_offset", 0x1E16A40, delta & 0xFFFFFFFF)
                pair.call("radio_save_offset", 0x1E16A06)
                if valid:
                    require(not factory.events, "Stored calibration changed")
                else:
                    correction, = factory.read(CONFIG+16, "h")
                    data = correction.to_bytes(4, "little", signed=True)
                    value = crc_hqx(data, 0).to_bytes(2, "little")+data
                    require(factory.events == [("write", 110, value)], "Signed calibration record")
    return pair.results()
