#include "btctrler/radio_config.h"
#include "btctrler/radio_analog.h"
#include "btctrler/radio_control.h"
#include "driver/br23.h"
#include "driver/delay.h"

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

void RF_mdm_init(void)
{
    BT_MODEM_PHASE &= ~0xfu;
    BT_MODEM_PHASE |= 8;
    BT_MODEM_DELAY &= ~0xffu;
    BT_MODEM_DELAY |= 54;
    BT_MODEM_DELAY &= ~0xff0000u;
    BT_MODEM_DELAY |= 54 << 16;
    BT_MODEM_DELAY &= ~0xff00u;
    BT_MODEM_DELAY |= 2 << 8;
    BT_MODEM_DELAY &= ~0xff000000u;
    BT_MODEM_DELAY |= 2 << 24;
    /* A field takes two writes, one that clears it and one that sets it, even
     * if the value is zero. */
    BT_MODEM_PHASE &= ~0xff0000u;
    BT_MODEM_PHASE |= 0;
    BT_MODEM_PHASE &= ~0xff000000u;
    BT_MODEM_PHASE |= 0;
    delay(10);
    BT_MODEM_OFFSET &= ~0xffu;
    BT_MODEM_OFFSET |= 0;
    BT_MODEM_OFFSET &= ~0xff00u;
    BT_MODEM_OFFSET |= 0;
    BT_COMMON_TIMING = 0xb9;
    BT_MODEM->control = 0x04ffd144;
    BT_MODEM->timing = 0x4e003cdf;
    BT_MODEM->tx_dc = 0x100000;
    BT_MODEM->modulation = MODEM_MODULATION;
    BT_MODEM->tx_iq = 0x80007878;
    BT_MODEM->rx_iq = 0x10640080;
    BT_MODEM->rx_control = 0;
    BT_MODEM->tx_control = 0;
    BT_MODEM->divider = 0x36000000 | rf.divider_21 | (rf.divider_40 << 8) | (rf.divider_50 << 16);
    BT_MODEM->filter = 0x7c6da040;
    BT_MODEM->gain = 0x0205c820;
}
