#include "sdk/btctrler/radio_rx_iq.h"
#include "sdk/btctrler/radio_analog.h"
#include "sdk/btctrler/radio_measure_port.h"
#include "sdk/btctrler/radio_trim.h"

enum { AVERAGES = 10, SETTLING = 2 };
enum { AMPLITUDE_FIRST = 64, AMPLITUDE_END = 180, PHASE_SWEEP = 30 };

static uint32_t settled_energy(void)
{
    uint32_t error;
    /* Let the mixer settle for ten conversions, discarding both
     * components, then sample the final I/Q pair again. */
    for (uint16_t sample = 0; sample < AVERAGES; ++sample) {
        RADIO_MEASURE(&BT_CALIBRATION->rx, RX_START, SETTLING);
        (void)BT_CALIBRATION->rx.i;
        (void)BT_CALIBRATION->rx.q;
    }
    RADIO_READ_ENERGY(error, &BT_CALIBRATION->rx);
    return error;
}

static uint32_t mean_energy(void)
{
    uint32_t sum = 0;
    for (uint16_t sample = 0; sample < AVERAGES; ++sample) {
        RADIO_MEASURE(&BT_CALIBRATION->rx, RX_START, SETTLING);
        uint32_t power;
        RADIO_READ_ENERGY(power, &BT_CALIBRATION->rx);
        sum += power;
    }
    /* Interpret the wrapping sum as signed before dividing. */
    return (int32_t)sum / AVERAGES;
}

void radio_measure_rx_iq(void)
{
    radio_analog_start();
    WIRELESS_ANALOG[6] &= 0xfe003fff;
    WIRELESS_ANALOG[6] |= 0x4000;
    WIRELESS_ANALOG[2] &= ~0x7000u;
    WIRELESS_ANALOG[1] &= ~0x03c00000u;
    WIRELESS_ANALOG[3] &= ~0xf7cu;
    WIRELESS_ANALOG[2] |= 0x6000;
    WIRELESS_ANALOG[1] |= 0xc00000;
    WIRELESS_ANALOG[3] |= 0xb24;
    WIRELESS_ANALOG[1] &= ~(1u << 18);
    WIRELESS_ANALOG[1] |= 1u << 19;
    WIRELESS_ANALOG[2] |= 0x80;
    WIRELESS_ANALOG[0] |= 1u << 18;
    WIRELESS_ANALOG[5] |= 7;
    WIRELESS_ANALOG[5] |= 0x840;
    WIRELESS_ANALOG[6] &= ~0x2000u;
    measure_source(RX_IQ);
    measure_control(RX_IQ);
    BT_MODEM->tx_iq &= 0xffffff;
    BT_MODEM->tx_iq |= 0x80000000;
    BT_MODEM->rx_iq &= ~(IQ_MASK << RX_IQ_PS3_SHIFT);

    uint32_t best = UINT32_MAX;
    int16_t setting = 0, value;
    for (value = AMPLITUDE_FIRST; value < AMPLITUDE_END; ++value) {
        BT_MODEM->rx_iq &= ~IQ_MASK;
        BT_MODEM->rx_iq |= (uint8_t)value;
        uint32_t error = settled_energy();
        if (error < best) {
            best = error;
            setting = value;
        }
    }
    BT_MODEM->rx_iq &= ~IQ_MASK;
    BT_MODEM->rx_iq |= (uint8_t)setting;
    radio_trim.rx_pu2 = setting;

    BT_MODEM->rx_iq &= ~(IQ_MASK << RX_IQ_PS3_SHIFT);
    BT_MODEM->rx_iq |= 0;

    /* A signed mean of -1 compares as UINT32_MAX. If every trial
     * ties, the amplitude remains the winning setting. */
    best = UINT32_MAX;
    for (value = -PHASE_SWEEP; value < PHASE_SWEEP; ++value) {
        BT_MODEM->rx_iq &= ~(IQ_MASK << RX_IQ_PS3_SHIFT);
        BT_MODEM->rx_iq |= (uint8_t)value << RX_IQ_PS3_SHIFT;
        uint32_t error = mean_energy();
        if (error < best) {
            best = error;
            setting = value;
        }
    }
    BT_MODEM->rx_iq &= ~(IQ_MASK << RX_IQ_PS3_SHIFT);
    BT_MODEM->rx_iq |= (uint8_t)setting << RX_IQ_PS3_SHIFT;
    radio_trim.rx_ps3 = setting;
    measure_stop(RX_IQ);
}
