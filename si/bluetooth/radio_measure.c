#pragma code_seg(".text.bt_rf_code")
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

static inline void measure_source(Measurement mode)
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
}

static inline void measure_control(Measurement mode)
{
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

static inline void measure_stop(Measurement mode)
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

static inline void trigger(const IqMeasurement *port, unsigned bit, unsigned settling)
{
    BT_CALIBRATION->control &= ~bit;
    delay(settling);
    BT_CALIBRATION->control |= bit;
    while (port->status & BUSY) {
    }
}

static inline uint32_t energy(const IqMeasurement *port)
{
    int i = (int16_t)(port->i >> 8);
    int q = (int16_t)(port->q >> 8);
    return (uint32_t)(i * i) + (uint32_t)(q * q);
}

static inline void set_dc_i(int value)
{
    BT_MODEM->tx_dc &= ~DC_MASK;
    BT_MODEM->tx_dc |= value & DC_MASK;
}

static inline void set_dc_q(int value)
{
    BT_MODEM->tx_dc &= ~(DC_MASK << Q_SHIFT);
    BT_MODEM->tx_dc |= (value & DC_MASK) << Q_SHIFT;
}

void radio_measure_tx_dc(void)
{
    radio_rx_trim_start();
    measure_source(TX_DC);
    measure_control(TX_DC);
    trigger(&BT_CALIBRATION->tx, TX_START, 5);
    /* The first Q/I pair sets the operating point for the second. */
    enum { FINAL_I, FINAL_Q, INITIAL_I, INITIAL_Q };
    int16_t offset = 0, in_phase = 0, quadrature = 0;
    for (int8_t pass = INITIAL_Q; pass >= FINAL_I; --pass) {
        uint32_t best = UINT32_MAX;
        for (int value = -100; value < 100; ++value) {
            switch (pass) {
                case FINAL_I:
                case INITIAL_I:
                    set_dc_i(value);
                    break;
                case FINAL_Q:
                    set_dc_q(value);
                    break;
                case INITIAL_Q:
                    set_dc_q(value);
                    BT_MODEM->tx_dc &= ~DC_MASK;
                    break;
            }
            trigger(&BT_CALIBRATION->tx, TX_START, 5);
            uint32_t error = energy(&BT_CALIBRATION->tx);
            if (error < best) {
                best = error;
                offset = value;
            }
        }
        switch (pass) {
            case INITIAL_I:
            case FINAL_I:
                set_dc_i(offset);
                in_phase = offset;
                break;
            case FINAL_Q:
            case INITIAL_Q:
                set_dc_q(offset);
                quadrature = offset;
                break;
        }
    }
    radio_trim.tx_i = in_phase;
    radio_trim.tx_q = quadrature;
    measure_stop(TX_DC);
}

static inline uint32_t rx_error(bool average)
{
    uint32_t sum = 0;
    for (uint16_t sample = 0; sample < AVERAGES; ++sample) {
        trigger(&BT_CALIBRATION->rx, RX_START, 2);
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
    measure_source(TX_IQ);
    measure_control(TX_IQ);
    BT_MODEM->tx_iq &= ~0xff00u;
    BT_MODEM->tx_iq |= 64 << 8;
    radio_trim.tx_pu2 = 64;
    trigger(&BT_CALIBRATION->tx, TX_START, 2);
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
