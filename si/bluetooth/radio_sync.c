#include "bluetooth/radio_link.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/exchange.h"
#include "driver/br23.h"

enum { SLOT_US = 625, PREAMBLE_US = 68, WINDOW_MARGIN = 20, BIT_MASK = 1023 };

static unsigned slot_phase(int value)
{
    return (value < 0 ? value + SLOT_US : value) & BIT_MASK;
}

void radio_sync_rx(RadioLink *link)
{
    RadioFrame *frame = link->frame;
    uint32_t offset = radio_clock_offset(link);
    frame->window = BT_RX_WINDOW + WINDOW_MARGIN;
    unsigned bit = frame->rx_bit & BIT_MASK;
    int delta = (int)bit - PREAMBLE_US - ((frame->window >> 1) & 2047);
    if (!(link->link_flags & LINK_TWS)) {
        int parity = (frame->rx_clock_low & 1) ? 1 : delta <= 0 ? 2 : 0;
        link->slot_phase = delta + parity * SLOT_US;
    }
    bool wide = link->wide_window;
    link->wide_window = 0;
    link->window_count = 0;
    unsigned previous = slot_phase(link->last_bit_offset);
    frame->bit_offset = slot_phase(delta);
    unsigned slots = frame->rx_bit >> 13;
    if (wide) {
        unsigned borrow = ((unsigned)delta >> 10) & 1;
        link->slot_correction = slots - borrow;
        offset = offset - slots + borrow;
        radio_set_offset(frame, offset);
    } else if (previous < 300 && frame->bit_offset > previous + 324) {
        link->slot_correction--;
        radio_set_offset(frame, ++offset);
    } else if (previous >= 325 && frame->bit_offset < previous - 324) {
        link->slot_correction++;
        radio_set_offset(frame, --offset);
    }
    link->last_bit_offset = delta;
    if (link->state != 3 && !link->sync_train && !link->broadcast_train)
        radio_frame_phase(link->frame, offset & 1);
}

static RadioLink *activity_link(RadioActivity *activity)
{
    return (RadioLink *)((uint8_t *)activity - offsetof(RadioLink, activity));
}

static unsigned resume_connection(RadioActivity *activity)
{
    RadioLink *link = activity_link(activity);
    link->state = 2;
    radio_frame_select(link->frame, radio_clock_offset(link) & 1);
    return 0;
}

static unsigned pause_connection(RadioActivity *activity)
{
    RadioLink *link = activity_link(activity);
    if (!link->test && link->state != 3) {
        link->state = 3;
        radio_frame_suspend(link->frame);
    }
    return 0;
}

const ActivityOps connection_ops = {resume_connection, pause_connection};
