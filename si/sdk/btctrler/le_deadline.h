#ifndef SI_LE_DEADLINE_H
#define SI_LE_DEADLINE_H

#include "sdk/btctrler/le_radio.h"

uint16_t le_sleep_event(LeSlot *slot);
uint16_t le_sleep_instant(LeSlot *slot);
uint16_t le_sleep_latency(LeSlot *slot);
int le_can_skip(LeSlot *slot);
unsigned le_sleep_interval(LeSlot *slot);
uint32_t le_sleep_timeout(void *context);

/* The slot at which the radio has to be awake. The event counter wraps at
 * 16 bits independently of the slot clock. */
static inline unsigned le_wake_deadline(LeSlot *slot, const LeRadio *radio, unsigned clock)
{
    /* Events to be awake for ahead of a pending connection update. */
    enum { UPDATE_EVENTS = 2 };
    if (!le_can_skip(slot))
        return clock;
    uint16_t skip = le_sleep_latency(slot);
    unsigned interval = le_sleep_interval(slot);
    uint16_t instant = le_sleep_instant(slot);
    uint16_t remaining = instant - le_sleep_event(slot);
    unsigned deadline = clock + skip * interval;
    if (radio->instant_valid && remaining >= UPDATE_EVENTS && skip + 1 >= remaining)
        deadline = clock + interval * (remaining - UPDATE_EVENTS);
    return deadline;
}

#endif
