#ifndef SI_DISCOVERY_IRQ_H
#define SI_DISCOVERY_IRQ_H

#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/discovery.h"
bool discovery_receive(RadioFrame *frame);
void discovery_timeout(void);

/* The frame stops searching and becomes the frame of a link. */
static inline void discovery_enable_link(RadioFrame *frame, bool initiator)
{
    frame->buffer_control &= ~FRAME_BUFFER_ROLE_MASK;
    frame->buffer_control |= initiator << FRAME_BUFFER_MASTER_SHIFT;
    frame->buffer_control &= ~FRAME_BUFFER_BIT_5;
    frame->buffer_control |= FRAME_BUFFER_LOW_BITS;
    frame->tx_control[0] |= FRAME_BANK_DONE;
    frame->tx_control[1] |= FRAME_BANK_DONE;
}

/* Change over to the other train once this one has been repeated for a period, in slots. */
static inline void discovery_update_train(RadioFrame *frame, uint8_t *train, uint32_t *last,
                                          uint32_t now, unsigned period)
{
    unsigned wrap = now > *last ? 0 : CLASSIC_CLOCK_WRAP;
    unsigned elapsed = now - *last + wrap;
    if (elapsed > period) {
        *last = now;
        *train = !*train;
        frame->format = (frame->format & ~FRAME_TRAIN) | (*train << FRAME_TRAIN_SHIFT);
    }
}

#endif
