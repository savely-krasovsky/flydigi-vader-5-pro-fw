#ifndef SI_LE_DEADLINE_H
#define SI_LE_DEADLINE_H

#include "bluetooth/le_radio.h"

enum {
    INTERVAL_LOW = 1,
    MODE = 2,
    EVENT = 3,
    INSTANT = 5,
    HOP = 6,
    LATENCY = 9,
    INTERVAL_HIGH = 15,
};

uint16_t le_sleep_event(LeSlot *slot);
uint16_t le_sleep_instant(LeSlot *slot);
uint16_t le_sleep_latency(LeSlot *slot);
int le_can_skip(LeSlot *slot);
unsigned le_sleep_interval(LeSlot *slot);
uint32_t le_sleep_timeout(void *context);

/* Reserve two events ahead of a pending connection update. The event
 * counter wraps at 16 bits independently of the radio slot clock. */
static inline unsigned le_wake_deadline(LeSlot *slot, const LeRadio *radio, unsigned clock)
{
    if (!le_can_skip(slot))
        return clock;
    uint16_t skip = le_sleep_latency(slot);
    unsigned interval = le_sleep_interval(slot);
    uint16_t instant = le_sleep_instant(slot);
    uint16_t remaining = instant - le_sleep_event(slot);
    unsigned deadline = clock + skip * interval;
    if (radio->instant_valid && remaining >= 2 && skip + 1 >= remaining)
        deadline = clock + interval * (remaining - 2);
    return deadline;
}

#endif
