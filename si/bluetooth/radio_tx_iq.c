#pragma code_seg(".text.bt_rf_code")
#include "bluetooth/radio_measure.h"
#include "bluetooth/radio_analog.h"
#include "bluetooth/radio_measure_port.h"
#include "bluetooth/radio_trim.h"

void radio_measure_tx_iq(void)
{
    const uint16_t reference = 64;
    radio_rx_trim_start();
    measure_source(TX_IQ);
    measure_control(TX_IQ);
    BT_MODEM->tx_iq &= ~0xff00u;
    BT_MODEM->tx_iq |= reference << 8;
    radio_trim.tx_pu2 = reference;
    RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, 2);

    int16_t setting = 0, value;
    uint32_t best = UINT32_MAX;
    for (value = 30; value < 90; ++value) {
        BT_MODEM->tx_iq &= ~0xffu;
        BT_MODEM->tx_iq |= (uint8_t)value;
        uint32_t error;
        RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, 2);
        RADIO_READ_ENERGY(error, &BT_CALIBRATION->tx);
        if (error < best) {
            best = error;
            setting = value;
        }
    }
    BT_MODEM->tx_iq &= ~0xffu;
    BT_MODEM->tx_iq |= (uint8_t)setting;
    uint16_t amplitude = setting;

    BT_MODEM->tx_iq &= ~0xff0000u;
    BT_MODEM->tx_iq |= 0;

    /* Keep the minimum phase error in the BR23 saved register across
     * the measurement delay. The amplitude pass has its own minimum. */
    register uint32_t phase_error __asm__("r4") = UINT32_MAX;
    for (value = -30; value < 30; ++value) {
        BT_MODEM->tx_iq &= ~(0xffu << 16);
        BT_MODEM->tx_iq |= (uint8_t)value << 16;
        __asm__ volatile("" : : "r"(phase_error));
        uint32_t error;
        RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, 2);
        RADIO_READ_ENERGY(error, &BT_CALIBRATION->tx);
        if (error < phase_error) {
            phase_error = error;
            setting = value;
        }
    }
    BT_MODEM->tx_iq &= ~(0xffu << 16);
    BT_MODEM->tx_iq |= ((uint32_t)setting << 16) & 0xff0000u;
    int16_t phase = setting;

    /* The ratio is integer before conversion to tenths. That makes
     * every gain in the sweep end up at either 60 or 120. */
    const uint16_t target = 120;
    uint16_t ratio;
    if (amplitude < reference)
        ratio = (reference / amplitude) * 10;
    else
        ratio = (amplitude / reference) * 10;
    uint16_t gain = (target * 10 / ratio) * 10;
    if (gain - (gain / 10) * 10 >= 5)
        gain = (gain + 10) / 10;
    else
        gain /= 10;

    radio_trim.tx_ps3 = phase;
    BT_MODEM->tx_iq &= ~0xff00u;
    BT_MODEM->tx_iq |= target << 8;
    BT_MODEM->tx_iq &= ~0xffu;
    BT_MODEM->tx_iq |= (uint8_t)gain;
    radio_trim.tx_pu1 = gain;
    radio_trim.tx_pu2 = target;
    measure_stop(TX_IQ);
}
