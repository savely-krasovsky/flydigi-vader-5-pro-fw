#include "sdk/btctrler/sniff_cycle.h"
#include "sdk/btctrler/classic_clock.h"
#include "include_lib/btstack/commands.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/sniff_schedule.h"
#include "sdk/btctrler/sniff_window.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"
#include <stdlib.h>

/* Two links whose windows get closer than this do not both stay in sniff mode.
 * The clients of the power manager are ready IDLE_MARGIN_SLOTS before a window. */
enum { MINIMUM_SEPARATION_SLOTS = 32, IDLE_MARGIN_SLOTS = 12 };

static void schedule_next(LmpConnection *connection, uint8_t adjust)
{
    SniffConnection *sniff = connection->sniff;
    uint32_t native;
    int remaining = sniff_remaining(connection, &native);
    int lead;
    if (adjust) {
        radio_sniff_window(connection->link, SNIFF_SUSPEND);
        lead = (int)radio_sniff_window(connection->link, SNIFF_ADJUST);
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
    sniff->wake_offset = (int8_t)lead;
    sniff->wake_instant = (native + delay) & (CLASSIC_CLOCK_WRAP - 1);
    if (connection->role == 0)
        slot_timer_schedule(sniff->timer, sniff_prepare, connection, delay, native);
    else
        slot_timer_schedule(sniff->timer, sniff_wake, connection, delay, native);
}

void sniff_request_exit(LmpConnection *connection)
{
    if (connection->link->link_flags & LINK_TWS || !connection->mode)
        return;
    SniffConnection *sniff = connection->sniff;
    if (!sniff || sniff->state & TRANSITION)
        return;
    sniff->state |= EXIT_PENDING;
    if (!(sniff->state & SNIFF_ACTIVE))
        lmp_request(connection, opcode_only, LMP_UNSNIFF_REQUEST);
}

void sniff_exit(LmpConnection *connection)
{
    if (connection->mode) {
        if (connection->sniff) {
            sniff_request_exit(connection);
            return;
        }
        connection->mode = MODE_ACTIVE;
    }
    mode_change(MODE_ACTIVE, connection->handle, 0);
}

static _Noreturn void sniff_invalid(void)
{
    cpu_assert_debug();
    for (;;) {
    }
}

static void schedule_single(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (sniff->state & TRANSITION) {
        schedule_next(connection, false);
        return;
    }
    schedule_next(connection, true);
    radio_idle_set_deadline(sniff->wake_instant - IDLE_MARGIN_SLOTS);
}

static void schedule_pair(LmpConnection *connection)
{
    if (!primary_sniff || !secondary_sniff)
        sniff_invalid();
    if ((primary_sniff->sniff->state & TRANSITION) ||
        (secondary_sniff->sniff->state & TRANSITION)) {
        schedule_next(connection, false);
        return;
    }
    schedule_next(connection, true);
    /* Scheduling can change the owner of either window. */
    LmpConnection *next = secondary_sniff;
    if (primary_sniff->sniff->wake_instant <= secondary_sniff->sniff->wake_instant)
        next = primary_sniff;
    radio_idle_set_deadline(next->sniff->wake_instant - IDLE_MARGIN_SLOTS);
    SniffConnection *first = primary_sniff->sniff;
    SniffConnection *second = secondary_sniff->sniff;
    if (first->interval == second->interval &&
        abs((int)(first->wake_instant - second->wake_instant)) < MINIMUM_SEPARATION_SLOTS)
        sniff_exit(secondary_sniff);
}

void sniff_sleep(void *context)
{
    LmpConnection *connection = context;
    uint8_t flags = connection->link->mode_flags;
    if (flags & MODE_UNSNIFF_SENT) {
        if (!(connection->sniff->state & SNIFF_STOPPING))
            sniff_invalid();
        sniff_end(connection, true);
        return;
    }
    /* A peer-initiated exit can clear the mode before the timer fires. */
    if (!connection->mode) {
        sniff_end(connection, true);
        return;
    }

    switch (active_sniff_links) {
        case 1:
            schedule_single(connection);
            break;
        case 2:
            schedule_pair(connection);
            break;
        default:
            break;
    }
    activity_run(NULL);
}
