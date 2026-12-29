#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/rx_banks.h"
#include "sdk/btctrler/slot_mask.h"
#include "sdk/btctrler/slots.h"
#include "driver/br23.h"

ClassicExchange classic_exchange __attribute__((section(".bd_base")));
uint8_t coexistence_timer;

enum { HOP_CHANNELS = 79 };

void radio_fill_channels(uint8_t zero_based)
{
    /* The carrier test uses MHz above 2400, normal operation above 2402. */
    uint8_t *table = classic_exchange.frequencies[0];
    unsigned offset = 2 * !zero_based;
    for (int8_t channel = 0; channel < HOP_CHANNELS; channel += 2)
        *table++ = channel + offset;
    for (int8_t channel = 1; channel < HOP_CHANNELS; channel += 2)
        *table++ = channel + offset;
}

void radio_coexistence(void *context)
{
    (void)context;
    slot_timer_reset(coexistence_timer, COEXISTENCE_SLOTS);
    bool held = schedule_flags & LE_RESERVED;
    unsigned available = radio_next_slot();
    if (!held) {
        if (!available) {
            interrupt_lock();
            schedule_flags |= LE_RESERVED;
            radio_schedule_bit(SLOT_DISABLED_BIT, true);
            interrupt_unlock();
        }
    } else if (available) {
        interrupt_lock();
        schedule_flags &= ~LE_RESERVED;
        if (schedule_flags & RADIO_ACTIVE)
            radio_apply_phase();
        interrupt_lock();
        if (coexistence_timer) {
            slot_timer_release(coexistence_timer);
            coexistence_timer = 0;
        }
        interrupt_unlock();
        interrupt_unlock();
    }
}

/* A position that moves by more than half a slot has passed the start of a slot,
 * backwards only if it was early in the slot before. */
enum { WRAP_THRESHOLD_US = 324, EARLY_US = 300 };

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
    frame->window = BT_RX_WINDOW + WINDOW_MARGIN_US;
    int16_t delta = (int16_t)radio_sync_error(frame);
    /* The link tracks both slot halves. Zero belongs to the end of
     * an even pair, while the frame phase below wraps only negative deltas. */
    if (!(link->link_flags & LINK_TWS)) {
        if (delta > 0)
            link->slot_phase = (frame->rx_clock_low & 1) ? delta + BT_SLOT_US : delta;
        else if (!(frame->rx_clock_low & 1))
            link->slot_phase = delta + 2 * BT_SLOT_US;
        else
            link->slot_phase = delta + BT_SLOT_US;
    }

    bool wide = link->wide_window;
    link->wide_window = 0;
    link->window_count = 0;

    int16_t last = link->last_bit_offset;
    int16_t previous = (int16_t)((last < 0 ? last + BT_SLOT_US : last) & FRAME_BIT_MASK);
    if (delta < 0)
        frame->bit_offset = (delta + BT_SLOT_US) & FRAME_BIT_MASK;
    else
        frame->bit_offset = delta & FRAME_BIT_MASK;

    /* The baseband supplies the slot count in a second sample. */
    uint8_t slots = frame->rx_bit >> FRAME_RX_SLOTS_SHIFT;
    if (wide) {
        uint8_t borrow = delta & POSITION_BORROW ? 1 : 0;
        offset = offset - slots + borrow;
        link->slot_correction = (int16_t)(slots - borrow);
        radio_set_offset(frame, (int32_t)offset);
    } else if (previous < EARLY_US && frame->bit_offset > previous + WRAP_THRESHOLD_US) {
        ++offset;
        link->slot_correction--;
        radio_set_offset(frame, (int32_t)offset);
    } else if (previous > WRAP_THRESHOLD_US && frame->bit_offset < previous - WRAP_THRESHOLD_US) {
        --offset;
        link->slot_correction++;
        radio_set_offset(frame, (int32_t)offset);
    }

    link->last_bit_offset = delta;
    if (link->state != TURN_PAUSED && !link->sync_train && !link->broadcast_train)
        radio_frame_phase(link->frame, offset & 1 ? SLOTS_ODD : SLOTS_EVEN);
}

void radio_link_enable(RadioFrame *frame, unsigned bank, uint8_t enable)
{
    volatile uint16_t *word = radio_bank_word(frame->link_control, bank);
    uint16_t control = *word;
    *word = enable == 0 ? control & ~FRAME_ENABLE : control | FRAME_ENABLE;
}

void radio_enable_rx(RadioFrame *frame, unsigned bank)
{
    if (!bank)
        frame->rx_control[0] &= ~FRAME_BANK_DONE;
    else
        frame->rx_control[1] &= ~FRAME_BANK_DONE;
    radio_link_enable(frame, bank, true);
}
