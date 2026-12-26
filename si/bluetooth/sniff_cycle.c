#include "bluetooth/sniff_schedule.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/sniff_window.h"
#include "bluetooth/commands.h"
#include "system/fault.h"
#include <stdlib.h>

/* The BR23 SDK groups the exit request and sleep callback in
 * classic_lmp_code. The timer chain uses short calls within this group. */
#define SNIFF_CODE __attribute__((section(".text.classic_lmp_code.sniff")))

enum {
    MINIMUM_SEPARATION = 32,
    IDLE_MARGIN = 12,
};

static void schedule_next(LmpConnection *connection, uint8_t adjust)
{
    SniffConnection *sniff = connection->sniff;
    uint32_t clock, native;
    radio_link_clocks(connection->link, &clock, &native);
    if (sniff->timing & 2)
        clock ^= 1u << 26;
    int remaining = sniff->offset - (int)(clock % sniff->interval);
    if (remaining < 0)
        remaining += sniff->interval;
    int lead;
    if (adjust) {
        radio_sniff_window(connection->link, SNIFF_SUSPEND);
        lead = radio_sniff_window(connection->link, SNIFF_ADJUST);
    } else {
        lead = PREPARE_SLOTS;
    }
    /* Roll past a missed anchor before enforcing the half-interval guard. */
    int delay;
    if (remaining <= lead)
        delay = remaining + sniff->interval - lead;
    else
        delay = remaining - lead;
    while (delay < sniff->interval / 2)
        delay += sniff->interval;
    sniff->wake_offset = lead;
    sniff->wake_instant = (native + delay) & (CLASSIC_CLOCK_WRAP - 1);
    if (connection->role == 0)
        slot_timer_schedule(sniff->timer, sniff_prepare, connection, delay, native);
    else
        slot_timer_schedule(sniff->timer, sniff_wake, connection, delay, native);
}

SNIFF_CODE void sniff_request_exit(LmpConnection *connection)
{
    if (connection->link->link_flags & LINK_TWS || !connection->mode)
        return;
    SniffConnection *sniff = connection->sniff;
    if (!sniff || sniff->state & TRANSITION)
        return;
    sniff->state |= EXIT_PENDING;
    if (!(sniff->state & SNIFF_ACTIVE))
        lmp_request(connection, opcode_only, UNSNIFF_REQUEST << 1);
}

SNIFF_CODE void sniff_exit(LmpConnection *connection)
{
    if (connection->mode) {
        if (connection->sniff) {
            sniff_request_exit(connection);
            return;
        }
        connection->mode = 0;
    }
    mode_change(0, connection->handle, 0);
}

SNIFF_CODE void sniff_sleep(void *context)
{
    LmpConnection *connection = context;
    uint8_t flags = connection->link->mode_flags;
    SniffConnection *sniff = connection->sniff;
    if (flags & MODE_UNSNIFF_SENT) {
        if (!(sniff->state & SNIFF_STOPPING))
            goto invalid;
        sniff_close(connection, true);
        connection->mode = 0;
        mode_change(0, connection->handle, 0);
        return;
    }
    /* A peer-initiated exit can clear the mode before the timer fires. */
    if (!connection->mode) {
        sniff_close(connection, true);
        connection->mode = 0;
        mode_change(0, connection->handle, 0);
        return;
    }

    switch (active_sniff_links) {
        case 1:
            if (sniff->state & TRANSITION) {
                schedule_next(connection, false);
            } else {
                schedule_next(connection, true);
                radio_idle_set_deadline(sniff->wake_instant - IDLE_MARGIN);
            }
            break;
        case 2:
            if (!primary_sniff || !secondary_sniff)
                goto invalid;
            if ((primary_sniff->sniff->state & TRANSITION) ||
                (secondary_sniff->sniff->state & TRANSITION)) {
                schedule_next(connection, false);
            } else {
                schedule_next(connection, true);
                /* Scheduling can change the owner of either window. */
                LmpConnection *next = secondary_sniff;
                if (primary_sniff->sniff->wake_instant <= secondary_sniff->sniff->wake_instant)
                    next = primary_sniff;
                radio_idle_set_deadline(next->sniff->wake_instant - IDLE_MARGIN);
                SniffConnection *first = primary_sniff->sniff;
                SniffConnection *second = secondary_sniff->sniff;
                if (first->interval == second->interval &&
                    abs((int)(first->wake_instant - second->wake_instant)) < MINIMUM_SEPARATION)
                    sniff_exit(secondary_sniff);
            }
            break;
    }
    activity_run(NULL);
    return;

invalid:
    cpu_assert_debug();
    for (;;) {
    }
}
