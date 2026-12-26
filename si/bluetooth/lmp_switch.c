#include "bluetooth/lmp_switch.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/radio_switch.h"
#include "bluetooth/slot_timer.h"

/* The BR23 Classic link manager keeps both callbacks next to the
 * scheduler. Immediate preparation uses a short call into this group. */
#define ROLE_CODE __attribute__((section(".text.classic_lmp_code.switch")))
enum {
    SWITCH_PENDING = 1 << 5,
    CLOCK_LIMIT = 0x41eb000,
    PREPARE_SLOTS = 2,
    MINIMUM_DELAY = 7,
};

ROLE_CODE void lmp_switch_prepare(void *context)
{
    LmpConnection *connection = context;
    interrupt_lock();
    if (connection->role_switch->timeout != UINT8_MAX) {
        slot_timer_release(connection->role_switch->timeout);
        connection->role_switch->timeout = UINT8_MAX;
    }
    activity_run_for(&connection->link->activity, 128);
    interrupt_unlock();
}

/* The switching instant is expressed in the old master's slot clock.
 * A slave changes one slot later, a master starts scanning two earlier. */
ROLE_CODE void lmp_switch_schedule(void *context)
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
        else if (now - instant > CLOCK_LIMIT)
            delay = CLASSIC_CLOCK_WRAP - now + instant;
        else
            delay = PREPARE_SLOTS;
        ++delay;
    } else {
        uint32_t now = radio_native_clock();
        uint32_t instant = connection->role_switch->instant - PREPARE_SLOTS;
        if (instant > now)
            delay = instant - now;
        else if (now - instant > CLOCK_LIMIT)
            delay = CLASSIC_CLOCK_WRAP - (now - instant);
        else
            delay = PREPARE_SLOTS;
    }
    connection->state |= SWITCH_PENDING;
    if (delay >= MINIMUM_DELAY) {
        slot_timer_set(connection->role_switch->timer, lmp_switch_begin, connection, delay);
        slot_timer_set(connection->role_switch->timeout, lmp_switch_prepare, connection,
                       delay - PREPARE_SLOTS);
    } else {
        lmp_switch_prepare(connection);
        slot_timer_set(connection->role_switch->timer, lmp_switch_begin, connection, delay);
    }
}

ROLE_CODE void lmp_switch_begin(void *context)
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
