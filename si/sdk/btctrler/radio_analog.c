#include "btctrler/radio_analog.h"
#include "btctrler/radio_config.h"
#include "driver/br23.h"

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
    unsigned ldo = 1u | ((rf.ldo & 3) << ANALOG_LDO_SHIFT);
    unsigned bias = 0x331d5000u | ((rf.bias & 31) << ANALOG_BIAS_SHIFT);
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
