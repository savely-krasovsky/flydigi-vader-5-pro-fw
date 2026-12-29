#include "sdk/btctrler/radio_analog.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/radio_control.h"
#include "driver/br23.h"
#include "driver/delay.h"

void radio_modem_start(void)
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
    BT_MODEM->divider = 0x36000000 | radio_config.divider_21 | (radio_config.divider_40 << 8) |
                        (radio_config.divider_50 << 16);
    BT_MODEM->filter = 0x7c6da040;
    BT_MODEM->gain = 0x0205c820;
}

void radio_analog_enable(unsigned enable)
{
    if (enable == 0) {
        WIRELESS_ANALOG[ANALOG_ENABLE] = 0;
        WIRELESS_ANALOG[21] = 0x80;
    } else {
        WIRELESS_ANALOG[ANALOG_ENABLE] = 0x7ffffffe;
        WIRELESS_ANALOG[21] = 0x67;
    }
}

void radio_analog_start(void)
{
    WIRELESS_ANALOG[21] |= 0x80;
    WIRELESS_ANALOG[0] = 0x448725;
    WIRELESS_ANALOG[ANALOG_RX_TRIM] = 0x0c1c0000;
    WIRELESS_ANALOG[2] = 0x0f717a80;
    WIRELESS_ANALOG[3] = 0x3a324b25;
    WIRELESS_ANALOG[4] = 0x219;
    WIRELESS_ANALOG[5] = 0x08b60bce;
    WIRELESS_ANALOG[6] = 0x1ffff4e0;
    WIRELESS_ANALOG[7] = 0;
    unsigned previous = WIRELESS_ANALOG[ANALOG_POWER];
    unsigned ldo = 1u | ((radio_config.ldo & 3) << ANALOG_LDO_SHIFT);
    unsigned bias = 0x331d5000u | ((radio_config.bias & 31) << ANALOG_BIAS_SHIFT);
    WIRELESS_ANALOG[ANALOG_POWER] = ldo | bias;
    if (previous & (1 << 26))
        WIRELESS_ANALOG[ANALOG_POWER] |= 1 << 26;
    WIRELESS_ANALOG[ANALOG_DETECTOR] = 0x1102;
    WIRELESS_ANALOG[ANALOG_DETECTOR] |= 0x0a1ba0e0;
    WIRELESS_ANALOG[ANALOG_SCAN] = 0x24fc000a;
}

void radio_rx_trim_start(void)
{
    radio_analog_start();
    WIRELESS_ANALOG[0] |= 1 << 18;
    WIRELESS_ANALOG[ANALOG_RX_TRIM] &= ~(1u << 19);
    WIRELESS_ANALOG[2] &= ~(1u << 7);
    WIRELESS_ANALOG[2] &= ~(7u << 12);
    WIRELESS_ANALOG[3] &= ~1u;
    WIRELESS_ANALOG[2] &= ~(1u << 24);
    WIRELESS_ANALOG[3] &= ~(15u << 8);
    WIRELESS_ANALOG[3] &= ~(1u << 7);
    WIRELESS_ANALOG[3] &= ~(31u << 2);
    WIRELESS_ANALOG[3] &= ~(1u << 20);
    WIRELESS_ANALOG[3] &= ~(1u << 21);
    WIRELESS_ANALOG[4] &= ~8u;
    WIRELESS_ANALOG[3] |= 0x320a80;
    WIRELESS_ANALOG[4] |= 8;
    WIRELESS_ANALOG[3] |= 1;
    WIRELESS_ANALOG[5] |= 3;
    WIRELESS_ANALOG[5] |= 0x840;
    WIRELESS_ANALOG[6] |= 0;
    WIRELESS_ANALOG[7] |= 0x18001;
}

void radio_test_power(bool enable)
{
    if (enable) {
        WIRELESS_ANALOG[ANALOG_DETECTOR] |= DETECTOR_ENABLE;
        WIRELESS_ANALOG[ANALOG_DETECTOR] |= 0x20;
        WIRELESS_ANALOG[ANALOG_DETECTOR] |= 0x40;
        WIRELESS_ANALOG[ANALOG_ENABLE] |= 0xe;
    } else {
        WIRELESS_ANALOG[ANALOG_DETECTOR] &= ~DETECTOR_ENABLE;
        WIRELESS_ANALOG[ANALOG_DETECTOR] &= ~0x20u;
        WIRELESS_ANALOG[ANALOG_DETECTOR] &= ~0x40u;
        WIRELESS_ANALOG[ANALOG_ENABLE] &= ~0xfu;
    }
}
