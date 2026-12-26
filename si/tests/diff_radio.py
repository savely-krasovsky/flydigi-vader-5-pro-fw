"""Shared BR/EDR and LE radio settings, including the second btif slot."""

from binascii import crc_hqx

from diff_storage import StoragePair, WINDOWS
from machine import RETURN, require
from records import Records
from storage import Storage

CONFIG = 0x493C


class Calibration(Records, Storage):
    read_size = 6

    def read_record(self, key, dst, size, arg):
        super().read_record(key, dst, size, arg)
        return self.read_size


def compare(elf, app):
    pair = StoragePair(elf, app, (*WINDOWS, (CONFIG, 1028)), Calibration)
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

    # Radio setup reads the record inline. Compare this slice before
    # the next independent calibration record (key 93) is requested.
    factory = pair.factory
    factory.hook(0x1E1704A, lambda *_: factory.cpu.set_reg("rets", RETURN))
    for offset in (-32768, -201, -200, -1, 0, 1, 200, 201, 32767, 65537):
        for size, mismatch in ((-1, 0), (5, 0), (6, 1), (6, 0x100), (6, 0)):
            body = offset.to_bytes(4, "little", signed=True)
            record = (crc_hqx(body, 0) ^ mismatch).to_bytes(2, "little")+body
            for cpu in pair.both:
                cpu.read_size = size
                cpu.records[110] = record
                cpu.write(CONFIG+16, "hB", 432, 3)
            factory.cpu.set_reg(12, CONFIG)
            pair.call("radio_restore_offset", 0x1E16FF8)
            valid = size == 6 and not mismatch
            narrowed = int.from_bytes(body[:2], "little", signed=True)
            expected = narrowed if valid and abs(narrowed) <= 200 else 0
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
