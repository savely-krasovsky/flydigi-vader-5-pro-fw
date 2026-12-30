"""The BR23 scan queue as seen by a client of the SDK."""

from addresses import at
from board import controller
from memory import Memory


def test_pmu_mux(elf):
    si = Memory(elf=elf)
    control = 4  # P3_ANA_CON4
    si.p33.regs[control] = 0xFA
    si.call("adc_pmu_detect_en", 1)
    assert si.p33.regs[control] == 0xEB
    # The ADC interrupt passes the upper halfword of AD_CH_WVDD.
    si.call("adc_pmu_ch_select", 0x70)
    assert si.p33.regs[control] == 0xE1
    si.call("adc_pmu_ch_select", 7)
    si.call("adc_pmu_detect_en", 0)
    assert si.p33.regs[control] == 0xEE


def test_adc_trim(si):
    for word in (0, 0xffff, 0xfc0f, 0x0215, *(1 << bit for bit in range(16))):
        si.write(at("boot_info", "trim"), "H", word)
        assert si.call("get_vbat_trim") == word & 0x0f
        assert si.call("get_vbg_trim") == (word >> 4) & 0x3f


def test_adc_queue(si):
    # The ninth slot holds an exclusive conversion outside the scan.
    queue = controller("adc_scan")
    si.store(queue, b"\xff" * 64)
    si.write(queue + 64, "IH", 9, 123)
    for slot, channel in enumerate(reversed(range(8))):
        assert si.call("adc_add_sample_ch", channel) == slot
        assert si.call("adc_get_value", channel) == 1
    assert si.call("adc_add_sample_ch", 9) == 8
    assert si.call("adc_get_value", 9) == 0
    assert si.read(queue + 64, "IH") == (9, 123)

    # A duplicate in a full queue keeps both its slot and its unsigned sum.
    si.write(controller("adc_scan.slots[7].sum"), "H", 0xffff)
    assert si.call("adc_add_sample_ch", 0) == 7
    assert si.call("adc_get_value", 0) == 0xffff


def test_adc_voltage(si):
    reference, battery = 15, 0x50000f
    si.write(at("boot_info", "trim"), "H", 0)
    si.store(controller("adc_scan"), b"\xff" * 72)
    si.write(controller("adc_scan.slots[0]"), "IH", reference, 1168)
    si.write(controller("adc_scan.slots[1]"), "IH", battery, 875)
    for channel, expected in ((reference, 1168), (battery, 875), (0, 0)):
        assert si.call("adc_get_voltage", channel) == expected
