#include "btctrler/radio_config.h"
#include "btctrler/radio_analog.h"
#include "driver/br23.h"

/* The LE and Classic vendor commands share this RF calibration group. */
uint8_t get_bt_osc_offset_flag(void)
{
    return rf.calibrated;
}

void bt_osc_offset_set(int32_t delta)
{
    if (!rf.calibrated)
        rf.oscillator_offset = (int16_t)(rf.oscillator_offset + (uint32_t)delta);
}

uint8_t get_bta_pll_bank(uint8_t frequency)
{
    const uint8_t *limit = rf.bank_limit;
    for (unsigned i = 1; i < RADIO_BANK_LIMITS; ++i)
        if (limit[i] > frequency)
            return rf.first_bank - (i - 1);
    return 0;
}

uint32_t read_bt_osc_internal(void)
{
    return (WIRELESS_ANALOG[ANALOG_POWER] >> ANALOG_TRIM_SHIFT) & 63;
}
