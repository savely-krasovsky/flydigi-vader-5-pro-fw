#include "bluetooth/radio_link.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"
#include "driver/br23.h"

enum {
    SLOT_US = 625,
    PREAMBLE_US = 68,
    WINDOW_MARGIN = 20,
    BIT_MASK = 1023,
    BORROW = 1 << 10,
    WRAP_THRESHOLD = 324
};

void radio_frame_phase(RadioFrame *frame, uint8_t phase)
{
    if (classic_exchange.current == frame) {
        classic_exchange.phase = phase;
        radio_schedule_enable(true);
    }
}

void radio_sync_rx(RadioLink *link)
{
    RadioFrame *frame = link->frame;
    uint32_t offset = frame_clock_offset(frame);
    frame->window = BT_RX_WINDOW + WINDOW_MARGIN;
    int16_t delta = (int)(frame->rx_bit & BIT_MASK) - PREAMBLE_US - ((frame->window >> 1) & 2047);
    /* The link tracks both slot halves. Zero belongs to the end of
     * an even pair, while the frame phase below wraps only negative deltas. */
    if (!(link->link_flags & LINK_TWS)) {
        if (delta > 0)
            link->slot_phase = (frame->rx_clock_low & 1) ? delta + SLOT_US : delta;
        else if (!(frame->rx_clock_low & 1))
            link->slot_phase = delta + 2 * SLOT_US;
        else
            link->slot_phase = delta + SLOT_US;
    }

    bool wide = link->wide_window;
    link->wide_window = 0;
    link->window_count = 0;

    int16_t last = link->last_bit_offset;
    int16_t previous = (last < 0 ? last + SLOT_US : last) & BIT_MASK;
    if (delta < 0)
        frame->bit_offset = (delta + SLOT_US) & BIT_MASK;
    else
        frame->bit_offset = delta & BIT_MASK;

    /* The baseband supplies the slot count in a second sample. */
    uint8_t slots = frame->rx_bit >> 13;
    if (wide) {
        uint8_t borrow;
        if (delta & BORROW)
            borrow = 1;
        else
            borrow = 0;
        offset = offset - slots + borrow;
        link->slot_correction = slots - borrow;
        radio_set_offset(frame, offset);
    } else if (previous < 300 && frame->bit_offset > previous + WRAP_THRESHOLD) {
        ++offset;
        link->slot_correction--;
        radio_set_offset(frame, offset);
    } else if (previous > WRAP_THRESHOLD && frame->bit_offset < previous - WRAP_THRESHOLD) {
        --offset;
        link->slot_correction++;
        radio_set_offset(frame, offset);
    }

    link->last_bit_offset = delta;
    if (link->state != 3 && !link->sync_train && !link->broadcast_train) {
        if (offset & 1)
            radio_frame_phase(link->frame, 1);
        else
            radio_frame_phase(link->frame, 0);
    }
}
