#include "bluetooth/radio_config.h"
#include "bluetooth/controller_task.h"
#include "bluetooth/le_scheduler.h"
#include "driver/br23.h"

RadioConfig radio_config = {
    .ldo = 3,
    .bias = 9,
    .divider_21 = 0x37,
    .divider_40 = 0x55,
    .divider_50 = 0x55,
};

void radio_set_clock(unsigned frequency)
{
    radio_config.cycles_per_us = frequency / 1000000;
    radio_config.pll_parameter = 10;
}

void radio_set_fixed_power(void)
{
    radio_config.classic_power = 4;
    radio_config.le_power = 4;
}

void radio_set_max_power(void)
{
    radio_config.maximum = (RadioPower){.classic = 10, .page = 5, .inquiry = 8, .le = 9};
}

uint8_t radio_pll_bank(uint8_t frequency)
{
    const uint8_t *limit = radio_config.bank_limit;
    for (unsigned i = 1; i < RADIO_BANK_LIMITS; ++i)
        if (limit[i] > frequency)
            return radio_config.first_bank - (i - 1);
    return 0;
}

unsigned radio_read_trim(void)
{
    return (WIRELESS_ANALOG[8] >> 13) & 63;
}

unsigned radio_next_slot(void)
{
    /* Classic tests availability against zero. The RF interface returns
     * the full lead time, including the held and inactive sentinels. */
    unsigned available = le_next_slot();
    return available;
}
