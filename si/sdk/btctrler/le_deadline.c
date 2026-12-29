#include "sdk/btctrler/le_deadline.h"
#include "sdk/btctrler/radio_sleep.h"

uint16_t le_sleep_event(LeSlot *slot)
{
    return le_anchor_read(slot, ANCHOR_EVENT) - 1;
}

uint16_t le_sleep_instant(LeSlot *slot)
{
    return le_anchor_read(slot, ANCHOR_INSTANT);
}

uint16_t le_sleep_latency(LeSlot *slot)
{
    return (le_anchor_read(slot, ANCHOR_LATENCY) >> ANCHOR_LATENCY_SHIFT) & ANCHOR_LATENCY_COUNT;
}

int le_can_skip(LeSlot *slot)
{
    LeRadio *radio = slot->radio;
    return radio->latency && radio->latency_state != LE_LATENCY_DISABLED && le_sleep_latency(slot);
}

unsigned le_sleep_interval(LeSlot *slot)
{
    unsigned low = le_anchor_read(slot, ANCHOR_PERIOD_LOW) & 0x7fff;
    unsigned high = le_anchor_read(slot, ANCHOR_PERIOD_HIGH) & ANCHOR_HIGH_BITS;
    return low | high << 16;
}

uint32_t le_sleep_timeout(void *context)
{
    enum { WAKE_MARGIN = 4 };
    LeSlot *slot = context;
    LeRadio *radio = slot->radio;
    unsigned start, deadline, now;
    do {
        if (LE_PORT->status & LE_RADIO_BUSY || le_event_pending())
            return 0;
        if (radio->instant_valid) {
            unsigned event = le_sleep_event(slot);
            if (event == le_sleep_instant(slot) - 1u)
                return 0;
        }
        start = le_clock(slot);
        deadline = le_wake_deadline(slot, radio, start);
        now = le_clock(slot);
    } while (!start && now > start);
    if (now <= WAKE_MARGIN || LE_PORT->status & LE_RADIO_BUSY || le_event_pending())
        return 0;
    return deadline < WAKE_MARGIN ? 0 : (deadline - WAKE_MARGIN) * BT_SLOT_US;
}
