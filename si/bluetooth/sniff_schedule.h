#ifndef SI_SNIFF_SCHEDULE_H
#define SI_SNIFF_SCHEDULE_H

#include "bluetooth/sniff.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/radio_idle.h"

enum {
    MODE_SNIFF = 2,
    PREPARE_SLOTS = 2,
    SNIFF_ACTIVE = 1,
    LOCAL_REQUEST = 4,
    SNIFF_STOPPING = 8,
    SNIFF_EXTENDING = 16,
    TRANSITION = SNIFF_STOPPING | SNIFF_EXTENDING,
    EXIT_PENDING = 0x80,
    SNIFF_REQUEST = LMP_SNIFF_REQUEST >> 1,
    UNSNIFF_REQUEST = LMP_UNSNIFF_REQUEST >> 1,
};

extern uint8_t active_sniff_links;

static inline uint8_t sniff_extension(const SniffConnection *sniff)
{
    return (sniff->state & SNIFF_EXTENDING) ? 4 : 0;
}

static inline void sniff_wake_primary(LmpConnection *connection)
{
    if (sniff_primary(connection)) {
        activity_restart();
        radio_idle_set_deadline(1);
    }
}

void sniff_begin(void *context);
void sniff_sleep(void *context);
void sniff_prepare(void *context);
void sniff_wake(void *context);
void sniff_schedule(LmpConnection *connection);
void sniff_accepted(LmpConnection *connection);
void sniff_stopped(LmpConnection *connection);

#endif
