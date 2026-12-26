#include "bluetooth/radio_measure.h"
#include "bluetooth/radio_analog.h"
#include "bluetooth/radio_trim.h"
#include "driver/br23.h"
#include "driver/delay.h"

enum {
    TX_START = 1u << 17,
    RX_START = 1u << 25,
    BUSY = 1u << 26,
    DC_MASK = 0x3ff,
    Q_SHIFT = 10,
    AVERAGES = 10,
};
typedef enum { TX_DC, TX_IQ, RX_IQ } Measurement;

static void measure_start(Measurement mode)
{
    if (mode == TX_IQ) {
        BT_CALIBRATION->control = 0;
        BT_CALIBRATION->clock = 0;
        BT_CALIBRATION->source = 0;
    } else {
        BT_CALIBRATION->source = 0;
        delay(2);
        BT_CALIBRATION->clock = 0;
        delay(2);
        BT_CALIBRATION->control = 0;
        delay(2);
    }
    BT_MODEM_OFFSET |= 1 << 16;
    delay(2);
    BT_MODEM_ENABLE |= 2;
    delay(2);
    BT_MODEM_ENABLE |= 4;
    delay(2);
    BT_CALIBRATION->source |= mode == TX_IQ ? 0x15 : 0x20;
    delay(2);
    BT_CALIBRATION->source |= 1 << 25;
    delay(2);
    if (mode != TX_DC)
        BT_CALIBRATION->source |= mode == RX_IQ ? 1 << 16 : 0;
    delay(2);
    if (mode != TX_DC)
        BT_CALIBRATION->source |= mode == RX_IQ ? 1 << 20 : 0;
    delay(2);
    BT_CALIBRATION->control |= mode == TX_IQ ? 0x2a : 0x20;
    delay(2);
    BT_CALIBRATION->control |= 1 << 8;
    delay(2);
    BT_CALIBRATION->control &= ~(1u << 9);
    delay(2);
    BT_CALIBRATION->control |= mode == RX_IQ ? 0 : 0xc00;
    delay(2);
    BT_CALIBRATION->control |= 1 << 16;
    delay(2);
    BT_CALIBRATION->control |= TX_START;
    delay(2);
    BT_CALIBRATION->control |= 1 << 21;
    delay(2);
    if (mode == RX_IQ) {
        delay(2);
        BT_CALIBRATION->control |= 1 << 24;
        delay(2);
        BT_CALIBRATION->control |= RX_START;
        delay(2);
        BT_CALIBRATION->control |= 1 << 29;
        delay(2);
    }
    BT_CALIBRATION->clock |= 0x80;
    delay(2);
    BT_CALIBRATION->clock |= 0x40;
    delay(2);
    BT_MODEM->filter |= 1 << 11;
}

static void measure_stop(Measurement mode)
{
    BT_MODEM_OFFSET &= ~(1u << 16);
    delay(2);
    BT_MODEM_ENABLE &= ~2u;
    delay(2);
    BT_MODEM_ENABLE &= ~4u;
    delay(2);
    if (mode == RX_IQ) {
        BT_CALIBRATION->source &= ~(3u << 24);
    } else {
        BT_CALIBRATION->control = 0;
        BT_CALIBRATION->clock = 0;
        BT_CALIBRATION->source = 0;
    }
    delay(2);
    BT_MODEM->filter &= ~(1u << 11);
}

static void trigger(const IqMeasurement *port, unsigned bit, unsigned settling)
{
    BT_CALIBRATION->control &= ~bit;
    delay(settling);
    BT_CALIBRATION->control |= bit;
    while (port->status & BUSY) {
    }
}

static uint32_t energy(const IqMeasurement *port)
{
    int i = (int16_t)(port->i >> 8);
    int q = (int16_t)(port->q >> 8);
    return (uint32_t)(i * i) + (uint32_t)(q * q);
}

static int sweep_dc(bool quadrature, bool reset_i)
{
    unsigned shift = quadrature ? Q_SHIFT : 0;
    unsigned best = UINT32_MAX;
    int offset = 0;
    for (int value = -100; value < 100; ++value) {
        BT_MODEM->tx_dc &= ~(DC_MASK << shift);
        BT_MODEM->tx_dc |= (value & DC_MASK) << shift;
        if (reset_i)
            BT_MODEM->tx_dc &= ~DC_MASK;
        trigger(&BT_CALIBRATION->tx, TX_START, 5);
        uint32_t error = energy(&BT_CALIBRATION->tx);
        if (error < best) {
            best = error;
            offset = value;
        }
    }
    BT_MODEM->tx_dc &= ~(DC_MASK << shift);
    BT_MODEM->tx_dc |= (offset & DC_MASK) << shift;
    return offset;
}

void radio_measure_tx_dc(void)
{
    radio_rx_trim_start();
    measure_start(TX_DC);
    trigger(&BT_CALIBRATION->tx, TX_START, 5);
    /* The first pair of sweeps sets the operating point for the second. */
    sweep_dc(true, true);
    sweep_dc(false, false);
    int q = sweep_dc(true, false);
    radio_trim.tx_i = sweep_dc(false, false);
    radio_trim.tx_q = q;
    measure_stop(TX_DC);
}

static uint32_t rx_error(bool average)
{
    uint32_t sum = 0;
    for (unsigned sample = 0; sample < AVERAGES; ++sample) {
        trigger(&BT_CALIBRATION->rx, RX_START, 2);
        sum += energy(&BT_CALIBRATION->rx);
    }
    /* The amplitude sweep discards ten readings, then reads the final
     * sample again. The phase sweep uses the signed mean of all ten. */
    if (!average)
        return energy(&BT_CALIBRATION->rx);
    return (int32_t)sum / AVERAGES;
}

static int sweep_iq(volatile uint32_t *control, unsigned shift, int first, int end, bool receive,
                    int setting)
{
    /* Both sweeps share the last winning setting. If every signed RX phase
     * average is -1, none beats UINT32_MAX and the amplitude survives. */
    uint32_t best = UINT32_MAX;
    for (int value = first; value < end; ++value) {
        *control &= ~(0xffu << shift);
        *control |= (uint8_t)value << shift;
        uint32_t error;
        if (receive) {
            error = rx_error(shift != 0);
        } else {
            trigger(&BT_CALIBRATION->tx, TX_START, 2);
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
    measure_start(TX_IQ);
    BT_MODEM->tx_iq &= ~0xff00u;
    BT_MODEM->tx_iq |= 64 << 8;
    radio_trim.tx_pu2 = 64;
    trigger(&BT_CALIBRATION->tx, TX_START, 2);
    unsigned amplitude = sweep_iq(&BT_MODEM->tx_iq, 0, 30, 90, false, 0);
    BT_MODEM->tx_iq &= ~0xff0000u;
    BT_MODEM->tx_iq |= 0;
    int phase = sweep_iq(&BT_MODEM->tx_iq, 16, -30, 30, false, amplitude);
    unsigned ratio = amplitude > 63 ? amplitude / 64 : 64 / amplitude;
    radio_trim.tx_ps3 = phase;
    BT_MODEM->tx_iq &= ~0xff00u;
    BT_MODEM->tx_iq |= 120 << 8;
    BT_MODEM->tx_iq &= ~0xffu;
    BT_MODEM->tx_iq |= 120 / ratio;
    radio_trim.tx_pu1 = 120 / ratio;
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
    measure_start(RX_IQ);
    BT_MODEM->tx_iq &= 0xffffff;
    BT_MODEM->tx_iq |= 0x80000000;
    BT_MODEM->rx_iq &= ~0xff00u;
    radio_trim.rx_pu2 = sweep_iq(&BT_MODEM->rx_iq, 0, 64, 180, true, 0);
    BT_MODEM->rx_iq &= ~0xff00u;
    BT_MODEM->rx_iq |= 0;
    radio_trim.rx_ps3 = sweep_iq(&BT_MODEM->rx_iq, 8, -30, 30, true, radio_trim.rx_pu2);
    measure_stop(RX_IQ);
}
