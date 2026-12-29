#ifndef SI_LMP_ROLE_H
#define SI_LMP_ROLE_H

#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/slot_timer.h"
#include "sdk/btctrler/slots.h"

/* Reuse a pending timer. A new slot belongs to the switch record that is
 * current when allocation returns. */
static inline uint8_t lmp_role_timer(LmpConnection *connection)
{
    uint8_t index = connection->role_switch->timer;
    if (index == UINT8_MAX) {
        index = slot_timer_allocate();
        connection->role_switch->timer = index;
    }
    return index;
}

void lmp_role_changed(unsigned role, RadioLink *link, unsigned status);
void lmp_role_request(LmpConnection *connection);
void lmp_role_switch(LmpConnection *connection);
void lmp_resume_encryption(LmpConnection *connection);

#endif
