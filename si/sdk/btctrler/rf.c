#include "btctrler/radio_config.h"
#include "cpu/br23/setup.h"

RadioConfig rf = {
    .ldo = 3,
    .bias = 9,
    .divider_21 = 0x37,
    .divider_40 = 0x55,
    .divider_50 = 0x55,
};

void bt_set_osc_cap(uint8_t cap_l, uint8_t cap_r)
{
    rf.cap_l = cap_l;
    rf.cap_r = cap_r;
}

void bt_max_pwr_set(uint8_t power, uint8_t page, uint8_t inquiry, uint8_t le)
{
    rf.maximum = (RadioPower){.classic = power, .page = page, .inquiry = inquiry, .le = le};
}

void bt_pll_para(uint32_t osc, uint32_t sys, uint8_t low_power, uint8_t xosc)
{
    /* BR23 keeps both options in the controller ABI but ignores them. */
    (void)low_power;
    (void)xosc;
    rf.cycles_per_us = sys / 1000000;
    rf.pll_parameter = osc / 2000000 - 2;
}
