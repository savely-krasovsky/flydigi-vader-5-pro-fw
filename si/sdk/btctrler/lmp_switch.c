#include "sdk/btctrler/lmp_switch.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/radio_switch.h"
#include "sdk/btctrler/slots.h"

enum {
    PREPARE_SLOTS = 2,
    MINIMUM_DELAY_SLOTS = 7,
    ACTIVITY_SLOTS = 128,
};

void lmp_switch_prepare(void *context)
{
    LmpConnection *connection = context;
    interrupt_lock();
    if (connection->role_switch->timeout != UINT8_MAX) {
        slot_timer_release(connection->role_switch->timeout);
        connection->role_switch->timeout = UINT8_MAX;
    }
    activity_run_for(&connection->link->activity, ACTIVITY_SLOTS);
    interrupt_unlock();
}

/* The switching instant is expressed in the old master's slot clock.
 * A slave changes one slot later, a master starts scanning two earlier. */
void lmp_switch_schedule(void *context)
{
    LmpConnection *connection = context;
    /* Timer programming and clock reads can publish a new switch context. */
    connection->role_switch->changed = 0;
    connection->role_switch->timeout = slot_timer_allocate();
    uint32_t delay;
    if (connection->role) {
        uint32_t now = radio_link_clock(connection->link);
        uint32_t instant = connection->role_switch->instant;
        if (instant > now)
            delay = instant - now;
        else if (now - instant > CLASSIC_CLOCK_HORIZON)
            delay = CLASSIC_CLOCK_WRAP - now + instant;
        else
            delay = PREPARE_SLOTS;
        ++delay;
    } else {
        uint32_t now = radio_native_clock();
        uint32_t instant = connection->role_switch->instant - PREPARE_SLOTS;
        if (instant > now)
            delay = instant - now;
        else if (now - instant > CLASSIC_CLOCK_HORIZON)
            delay = CLASSIC_CLOCK_WRAP - (now - instant);
        else
            delay = PREPARE_SLOTS;
    }
    connection->state |= ROLE_SWITCH_PENDING;
    if (delay >= MINIMUM_DELAY_SLOTS) {
        slot_timer_set(connection->role_switch->timer, lmp_switch_begin, connection, delay);
        slot_timer_set(connection->role_switch->timeout, lmp_switch_prepare, connection,
                       delay - PREPARE_SLOTS);
    } else {
        lmp_switch_prepare(connection);
        slot_timer_set(connection->role_switch->timer, lmp_switch_begin, connection, delay);
    }
}

void lmp_switch_begin(void *context)
{
    LmpConnection *connection = context;
    interrupt_lock();
    slot_timer_release(connection->role_switch->timer);
    connection->role_switch->timer = UINT8_MAX;
    interrupt_unlock();
    RoleSwitch *change = connection->role_switch;
    change->context = connection;
    if (!connection->role)
        radio_role_scan(connection->link, change->offset);
    else
        radio_role_page(connection->link, change->offset);
}
