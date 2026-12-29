#ifndef SI_SNIFF_SCHEDULE_H
#define SI_SNIFF_SCHEDULE_H

#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/radio_idle.h"
#include "sdk/btctrler/sniff.h"

/* SniffConnection.state */
enum {
    SNIFF_ACTIVE = 1 << 0,
    LOCAL_REQUEST = 1 << 2,
    SNIFF_STOPPING = 1 << 3,
    SNIFF_EXTENDING = 1 << 4,
    TRANSITION = SNIFF_STOPPING | SNIFF_EXTENDING,
    EXIT_PENDING = 1 << 7,
};

/* The radio is prepared this long before an anchor, and listens this much longer
 * while the end of sniff mode is negotiated. */
enum { PREPARE_SLOTS = 2, EXTENSION_SLOTS = 4 };

/* The slots until the next anchor. The native clock is sampled together with it. */
static inline int sniff_remaining(LmpConnection *connection, uint32_t *native)
{
    const SniffConnection *sniff = connection->sniff;
    uint32_t clock;
    radio_link_clocks(connection->link, &clock, native);
    clock = classic_anchor_clock(clock, sniff->timing);
    int remaining = sniff->offset - (int)(clock % sniff->interval);
    if (remaining < 0)
        remaining += sniff->interval;
    return remaining;
}

static inline uint8_t sniff_extension(const SniffConnection *sniff)
{
    return (sniff->state & SNIFF_EXTENDING) ? EXTENSION_SLOTS : 0;
}

static inline void sniff_wake_primary(LmpConnection *connection)
{
    if (sniff_primary(connection)) {
        activity_restart();
        radio_idle_set_deadline(1);
    }
}

void sniff_prepare(void *context);
void sniff_wake(void *context);
void sniff_schedule(LmpConnection *connection);
void sniff_accepted(LmpConnection *connection);

#endif
