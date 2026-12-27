#ifndef SI_BLUETOOTH_RX_BANKS_H
#define SI_BLUETOOTH_RX_BANKS_H

#include "bluetooth/baseband.h"

typedef struct {
    uint8_t low, high;
} RadioRxSnapshot;

/* Sample both bank controls once. The requester's toggle is latched
 * separately because ACL and DUT read it at different times. */
static inline RadioRxSnapshot radio_rx_snapshot(const RadioFrame *frame)
{
    RadioRxSnapshot ready;
    ready.low = frame->rx_control[0];
    ready.high = frame->rx_control[1];
    return ready;
}

static inline unsigned radio_rx_select(RadioRxSnapshot ready, unsigned first, unsigned fallback)
{
    if (first) {
        if (ready.high & 1)
            return 1;
        if (ready.low & 1)
            return 0;
    } else {
        if (ready.low & 1)
            return 0;
        if (ready.high & 1)
            return 1;
    }
    return fallback;
}

static inline bool radio_rx_advance(RadioRxSnapshot *ready, unsigned bank)
{
    if (bank) {
        ready->high = 0;
        return ready->low;
    }
    ready->low = 0;
    return ready->high;
}

void radio_process_rx(RadioLink *link, RadioFrame *frame, unsigned first,
                      const RadioRxSnapshot *pending, unsigned slot);

#endif
