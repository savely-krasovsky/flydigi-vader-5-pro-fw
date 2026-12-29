#ifndef SI_RADIO_MEASURE_PORT_H
#define SI_RADIO_MEASURE_PORT_H

#include "sdk/btctrler/radio_control.h"
#include "driver/br23.h"
#include "driver/delay.h"

enum {
    TX_START = 1u << 17,
    RX_START = 1u << 25,
    BUSY = 1u << 26,
};
/* The measurement port has its own signal source and two converters. The other bits
 * that these functions set are not documented. */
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
    BT_MODEM_OFFSET |= MODEM_OFFSET_CALIBRATE;
    delay(2);
    BT_MODEM_ENABLE |= MODEM_CALIBRATE;
    delay(2);
    BT_MODEM_ENABLE |= MODEM_MEASURE;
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
    BT_MODEM->filter |= MODEM_FILTER_MEASURE;
}

static inline void measure_stop(Measurement mode)
{
    BT_MODEM_OFFSET &= ~MODEM_OFFSET_CALIBRATE;
    delay(2);
    BT_MODEM_ENABLE &= ~MODEM_CALIBRATE;
    delay(2);
    BT_MODEM_ENABLE &= ~MODEM_MEASURE;
    delay(2);
    if (mode == RX_IQ) {
        BT_CALIBRATION->source &= ~(3u << 24);
    } else {
        BT_CALIBRATION->control = 0;
        BT_CALIBRATION->clock = 0;
        BT_CALIBRATION->source = 0;
    }
    delay(2);
    BT_MODEM->filter &= ~MODEM_FILTER_MEASURE;
}

/* Drop the request, allow the measurement path to settle and
 * strobe the selected converter before polling its busy bit. */
#define RADIO_MEASURE(port, request, settling)                                                     \
    do {                                                                                           \
        BT_CALIBRATION->control &= ~(request);                                                     \
        delay(settling);                                                                           \
        BT_CALIBRATION->control |= (request);                                                      \
        while ((port)->status & BUSY) {                                                            \
        }                                                                                          \
    } while (0)

/* The two ordered volatile reads belong to one conversion. Keep both
 * squares unsigned when adding them so two full-scale inputs fit. */
#define RADIO_READ_ENERGY(result, port)                                                            \
    do {                                                                                           \
        const IqMeasurement *source = (port);                                                      \
        int i = (int16_t)(source->i >> 8);                                                         \
        int q = (int16_t)(source->q >> 8);                                                         \
        (result) = (uint32_t)(i * i) + (uint32_t)(q * q);                                          \
    } while (0)

#endif
