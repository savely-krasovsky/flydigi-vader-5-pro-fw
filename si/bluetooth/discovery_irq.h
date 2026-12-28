#ifndef SI_DISCOVERY_IRQ_H
#define SI_DISCOVERY_IRQ_H

#include "bluetooth/classic_clock.h"
#include "bluetooth/discovery.h"

/* Page, inquiry and role-switch completions all run on vector 27.
 * Each path specializes the direction and the train period. */
static inline void discovery_enable_link(RadioFrame *frame, bool initiator)
{
    frame->buffer_control &= ~0xf00u;
    frame->buffer_control |= initiator << 8;
    frame->buffer_control &= ~32u;
    frame->buffer_control |= 3;
    frame->tx_control[0] |= 1;
    frame->tx_control[1] |= 1;
}

static inline void discovery_update_train(RadioFrame *frame, uint8_t *train, uint32_t *last,
                                          uint32_t now, unsigned period)
{
    unsigned wrap = now <= *last ? CLASSIC_CLOCK_WRAP : 0;
    unsigned elapsed = now - *last + wrap;
    if (elapsed > period) {
        *last = now;
        *train = !*train;
        frame->format = (frame->format & 0x7f) | (*train << 7);
    }
}

#endif
