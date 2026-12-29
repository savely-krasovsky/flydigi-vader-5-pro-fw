#include "sdk/btctrler/radio_tx_iq.h"
#include "sdk/btctrler/radio_analog.h"
#include "sdk/btctrler/radio_measure_port.h"
#include "sdk/btctrler/radio_trim.h"

enum { AMPLITUDE_FIRST = 30, AMPLITUDE_END = 90, PHASE_SWEEP = 30, SETTLING = 2 };

void radio_measure_tx_iq(void)
{
    const uint16_t reference = 64;
    radio_rx_trim_start();
    measure_source(TX_IQ);
    measure_control(TX_IQ);
    BT_MODEM->tx_iq &= ~(IQ_MASK << TX_IQ_PU2_SHIFT);
    BT_MODEM->tx_iq |= reference << TX_IQ_PU2_SHIFT;
    radio_trim.tx_pu2 = (int16_t)reference;
    RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, SETTLING);

    int16_t setting = 0, value;
    uint32_t best = UINT32_MAX;
    for (value = AMPLITUDE_FIRST; value < AMPLITUDE_END; ++value) {
        BT_MODEM->tx_iq &= ~IQ_MASK;
        BT_MODEM->tx_iq |= (uint8_t)value;
        uint32_t error;
        RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, SETTLING);
        RADIO_READ_ENERGY(error, &BT_CALIBRATION->tx);
        if (error < best) {
            best = error;
            setting = value;
        }
    }
    BT_MODEM->tx_iq &= ~IQ_MASK;
    BT_MODEM->tx_iq |= (uint8_t)setting;
    uint16_t amplitude = setting;

    BT_MODEM->tx_iq &= ~(IQ_MASK << TX_IQ_PS3_SHIFT);
    BT_MODEM->tx_iq |= 0;

    uint32_t phase_error = UINT32_MAX;
    for (value = -PHASE_SWEEP; value < PHASE_SWEEP; ++value) {
        BT_MODEM->tx_iq &= ~(IQ_MASK << TX_IQ_PS3_SHIFT);
        BT_MODEM->tx_iq |= (uint8_t)value << TX_IQ_PS3_SHIFT;
        uint32_t error;
        RADIO_MEASURE(&BT_CALIBRATION->tx, TX_START, SETTLING);
        RADIO_READ_ENERGY(error, &BT_CALIBRATION->tx);
        if (error < phase_error) {
            phase_error = error;
            setting = value;
        }
    }
    BT_MODEM->tx_iq &= ~(IQ_MASK << TX_IQ_PS3_SHIFT);
    BT_MODEM->tx_iq |= ((uint32_t)setting << TX_IQ_PS3_SHIFT) & (IQ_MASK << TX_IQ_PS3_SHIFT);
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
    BT_MODEM->tx_iq &= ~(IQ_MASK << TX_IQ_PU2_SHIFT);
    BT_MODEM->tx_iq |= target << TX_IQ_PU2_SHIFT;
    BT_MODEM->tx_iq &= ~IQ_MASK;
    BT_MODEM->tx_iq |= (uint8_t)gain;
    radio_trim.tx_pu1 = (int16_t)gain;
    radio_trim.tx_pu2 = (int16_t)target;
    measure_stop(TX_IQ);
}
