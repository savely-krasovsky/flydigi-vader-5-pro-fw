"""BR23 controller setters write only the assigned fields of the shared radio table."""


def test_rf_settings(si):
    address, size = si.image.objects["rf"]
    assert size == 1028
    for field, offset in (("cap_l", 2), ("cap_r", 3), ("ldo", 4), ("bias", 5),
                          ("divider_21", 6), ("divider_40", 7), ("divider_50", 8),
                          ("cycles_per_us", 11), ("pll_parameter", 12), ("oscillator_offset", 16),
                          ("calibrated", 18), ("tx_rx_status", 23), ("bank_limit", 24),
                          ("first_bank", 55), ("pll", 56)):
        assert si.image.address("rf", field) == address + offset
    expected = bytearray([0xa5]) * size
    si.store(address, expected)
    si.call("bt_set_osc_cap", 3, 12)
    expected[2:4] = bytes((3, 12))
    assert si.load(address, size) == expected

    # One nibble per power setting. Upper bits must not spill into its neighbour.
    for args, word in (((10, 5, 8, 9), 0x985a), ((0xf0, 0x21, 0x72, 0xe3), 0x3210)):
        si.call("bt_max_pwr_set", *args)
        expected[:2] = word.to_bytes(2, "little")
        assert si.load(address, size) == expected

    for osc, sys, delay, pll in ((24000000, 96000000, 96, 10), (25999999, 999999, 0, 10),
                                 (26000000, 256000000, 0, 11)):
        si.call("bt_pll_para", osc, sys, 0, 0)
        expected[11:13] = bytes((delay, pll))
        assert si.load(address, size) == expected
