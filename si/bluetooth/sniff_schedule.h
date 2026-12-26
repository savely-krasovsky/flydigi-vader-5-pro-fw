#ifndef SI_SNIFF_SCHEDULE_H
#define SI_SNIFF_SCHEDULE_H

#include "bluetooth/sniff.h"

enum {
    MODE_SNIFF = 2,
    SNIFF_ACTIVE = 1,
    LOCAL_REQUEST = 4,
    SNIFF_STOPPING = 8,
    SNIFF_EXTENDING = 16,
    TRANSITION = SNIFF_STOPPING | SNIFF_EXTENDING,
    EXIT_PENDING = 0x80,
    UNSNIFF_REQUEST = 24,
};

extern uint8_t active_sniff_links;

void sniff_schedule(LmpConnection *connection);
void sniff_accepted(LmpConnection *connection);
void sniff_stopped(LmpConnection *connection);

#endif
