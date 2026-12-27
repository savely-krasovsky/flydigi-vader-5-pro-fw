#pragma code_seg(".text.bt_rf_code")
#include "bluetooth/radio_measure.h"
#include "bluetooth/radio_analog.h"
#include "bluetooth/radio_measure_port.h"
#include "bluetooth/radio_trim.h"

enum { AVERAGES = 10 };

static inline uint32_t rx_error(bool average)
{
    uint32_t sum = 0;
    for (uint16_t sample = 0; sample < AVERAGES; ++sample) {
        RADIO_MEASURE(&BT_CALIBRATION->rx, RX_START, 2);
        sum += energy(&BT_CALIBRATION->rx);
    }
    /* The amplitude sweep discards ten readings, then reads the final
     * sample again. The phase sweep uses the signed mean of all ten. */
    if (!average)
        return energy(&BT_CALIBRATION->rx);
    return (int32_t)sum / AVERAGES;
}

static inline int16_t sweep_iq(volatile uint32_t *control, unsigned shift, int16_t first,
                               int16_t end, bool receive, int16_t setting)
{
    /* Both sweeps share the last winning setting. If every signed RX phase
     * average is -1, none beats UINT32_MAX and the amplitude survives. */
    uint32_t best = UINT32_MAX;
    for (int16_t value = first; value < end; ++value) {
        *control &= ~(0xffu << shift);
        *control |= (uint8_t)value << shift;
        uint32_t error;
        if (receive) {
            error = rx_error(shift != 0);
        } else {
            RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, 2);
            error = energy(&BT_CALIBRATION->tx);
        }
        if (error < best) {
            best = error;
            setting = value;
        }
    }
    *control &= ~(0xffu << shift);
    *control |= (uint8_t)setting << shift;
    return setting;
}

void radio_measure_tx_iq(void)
{
    radio_rx_trim_start();
    measure_source(TX_IQ);
    measure_control(TX_IQ);
    BT_MODEM->tx_iq &= ~0xff00u;
    BT_MODEM->tx_iq |= 64 << 8;
    radio_trim.tx_pu2 = 64;
    RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, 2);
    uint16_t amplitude = sweep_iq(&BT_MODEM->tx_iq, 0, 30, 90, false, 0);
    BT_MODEM->tx_iq &= ~0xff0000u;
    BT_MODEM->tx_iq |= 0;
    int16_t phase = sweep_iq(&BT_MODEM->tx_iq, 16, -30, 30, false, amplitude);
    /* The ratio is integer before conversion to tenths. That makes
     * every gain in the sweep end up at either 60 or 120. */
    uint16_t ratio = (amplitude > 63 ? amplitude / 64 : 64 / amplitude) * 10;
    uint16_t tenths = (1200 / ratio) * 10;
    uint16_t gain = tenths / 10;
    if (tenths % 10 >= 5)
        ++gain;
    radio_trim.tx_ps3 = phase;
    BT_MODEM->tx_iq &= ~0xff00u;
    BT_MODEM->tx_iq |= 120 << 8;
    BT_MODEM->tx_iq &= ~0xffu;
    BT_MODEM->tx_iq |= gain;
    radio_trim.tx_pu1 = gain;
    radio_trim.tx_pu2 = 120;
    measure_stop(TX_IQ);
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
    BT_MODEM->rx_iq &= ~0xff00u;
    radio_trim.rx_pu2 = sweep_iq(&BT_MODEM->rx_iq, 0, 64, 180, true, 0);
    BT_MODEM->rx_iq &= ~0xff00u;
    BT_MODEM->rx_iq |= 0;
    radio_trim.rx_ps3 = sweep_iq(&BT_MODEM->rx_iq, 8, -30, 30, true, radio_trim.rx_pu2);
    measure_stop(RX_IQ);
}
