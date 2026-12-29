#ifndef SI_BLUETOOTH_RX_BANKS_H
#define SI_BLUETOOTH_RX_BANKS_H

#include "sdk/btctrler/exchange.h"

/* The bank while neither of the two has a packet. */
enum { NO_BANK = UINT8_MAX };

/* A role scan can retain the empty-bank marker (0xff).
 * The BR23 applies the halfword displacement to the exchange address
 * even then. Both addresses still fall inside the RX pool. */
_Static_assert(offsetof(ClassicExchange, frames[0].link_control) + UINT8_MAX * sizeof(uint16_t) >=
                       offsetof(ClassicExchange, rx) &&
                   offsetof(ClassicExchange, frames[RADIO_FRAMES - 1].rx_status) +
                           (UINT8_MAX + 1) * sizeof(uint16_t) <=
                       offsetof(ClassicExchange, voice),
               "Role scan empty bank in Classic RX memory");

static inline volatile uint16_t *radio_bank_word(volatile uint16_t *field, unsigned bank)
{
    return (volatile uint16_t *)((uintptr_t)field + bank * sizeof *field);
}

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
    unsigned bank = fallback;
    if (first) {
        if (ready.high & FRAME_BANK_DONE)
            bank = 1;
        else if (ready.low & FRAME_BANK_DONE)
            bank = 0;
    } else {
        if (ready.low & FRAME_BANK_DONE)
            bank = 0;
        else if (ready.high & FRAME_BANK_DONE)
            bank = 1;
    }
    return bank;
}

/* Drop the bank from the snapshot. False if the other one has nothing either. */
static inline bool radio_rx_advance(RadioRxSnapshot *ready, unsigned bank)
{
    uint8_t pending = bank ? ready->low : ready->high;
    ready->high = bank ? 0 : ready->high;
    ready->low = bank ? ready->low : 0;
    return pending;
}

#endif
