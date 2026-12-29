#include "sdk/btctrler/radio_config.h"
#include "include_lib/btctrler/controller_task.h"
#include "sdk/btctrler/le_scheduler.h"
#include "sdk/btctrler/radio_analog.h"
#include "include_lib/btctrler/radio_setup.h"
#include "cpu/br23/setup.h"
#include "driver/br23.h"
#include "driver/crc.h"
#include "storage/router.h"

RadioConfig radio_config = {
    .ldo = 3,
    .bias = 9,
    .divider_21 = 0x37,
    .divider_40 = 0x55,
    .divider_50 = 0x55,
};

enum { HZ_PER_MHZ = 1000000 };

void radio_set_clock(unsigned frequency)
{
    radio_config.cycles_per_us = frequency / HZ_PER_MHZ;
    radio_config.pll_parameter = 10;
}

void radio_set_default_caps(void)
{
    enum { DEFAULT_CAP = 4 };
    radio_config.cap_l = DEFAULT_CAP;
    radio_config.cap_r = DEFAULT_CAP;
}

/* The power levels index the tables in radio_frame.c. */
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
    return (WIRELESS_ANALOG[ANALOG_POWER] >> ANALOG_TRIM_SHIFT) & 63;
}

unsigned radio_next_slot(void)
{
    /* Classic tests availability against zero. The RF interface returns
     * the full lead time, including the held and inactive sentinels. */
    return le_next_slot();
}

/* The LE and Classic vendor commands share this RF calibration group. */
uint8_t radio_calibrated(void)
{
    return radio_config.calibrated;
}

void radio_save_offset(void)
{
    if (!radio_config.calibrated) {
        OscillatorRecord record;
        record.offset = radio_config.oscillator_offset;
        record.crc = crc16(&record.offset, sizeof record.offset);
        records_write(RECORD_OSCILLATOR, &record, sizeof record);
    }
}

void radio_adjust_offset(int delta)
{
    if (!radio_config.calibrated)
        radio_config.oscillator_offset = (int16_t)(radio_config.oscillator_offset + delta);
}
