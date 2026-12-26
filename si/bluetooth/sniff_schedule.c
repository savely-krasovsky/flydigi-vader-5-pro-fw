#include "bluetooth/sniff_schedule.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/commands.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/sniff_window.h"
#include "system/fault.h"
#include <stdlib.h>

enum {
    CLOCK_MASK = (1 << 27) - 1,
    CLOCK_WRAP_GUARD = 4800,
    MINIMUM_INTERVAL = 64,
    MINIMUM_SEPARATION = 32,
    IDLE_MARGIN = 12,
    PREPARE_SLOTS = 2,
};

uint8_t active_sniff_links;

static void sniff_sleep(void *context);
static void sniff_wake(void *context);

static unsigned active_slots(const SniffConnection *sniff)
{
    return 2 * sniff->attempts + ((sniff->state & SNIFF_EXTENDING) ? 4 : 0);
}

static void wake_primary(LmpConnection *connection)
{
    if (sniff_primary(connection)) {
        activity_restart();
        radio_idle_set_deadline(1);
    }
}

static void sniff_begin(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    wake_primary(connection);
    radio_sniff_window(connection->link, SNIFF_INIT);
    interrupt_lock();
    sniff->state |= SNIFF_ACTIVE;
    ++active_sniff_links;
    interrupt_unlock();
    sniff->wake_instant = (radio_native_clock() + sniff->interval) & CLOCK_MASK;
    radio_idle_enable();
    radio_sniff_window(connection->link, SNIFF_START);
    activity_enable(&connection->link->activity, false);
    activity_run(&connection->link->activity);
    slot_timer_set(sniff->timer, sniff_sleep, connection, active_slots(sniff));
}

/* The master suspends its frame two slots before reopening the window.
 * The slave already accounts for the extra receive time in its wake offset. */
static void sniff_prepare(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    radio_sniff_window(connection->link, SNIFF_SUSPEND);
    slot_timer_set(sniff->timer, sniff_wake, connection, PREPARE_SLOTS);
}

static void schedule_next(LmpConnection *connection, bool adjust)
{
    SniffConnection *sniff = connection->sniff;
    uint32_t clock, native;
    radio_link_clocks(connection->link, &clock, &native);
    if (sniff->timing & 2)
        clock ^= 1u << 26;
    int remaining = sniff->offset - (int)(clock % sniff->interval);
    if (remaining < 0)
        remaining += sniff->interval;
    int lead = PREPARE_SLOTS;
    if (adjust) {
        radio_sniff_window(connection->link, SNIFF_SUSPEND);
        lead = radio_sniff_window(connection->link, SNIFF_ADJUST);
    }
    int delay = remaining - lead;
    while (delay < sniff->interval / 2)
        delay += sniff->interval;
    sniff->wake_offset = lead;
    sniff->wake_instant = (native + delay) & CLOCK_MASK;
    slot_timer_schedule(sniff->timer, connection->role ? sniff_wake : sniff_prepare, connection,
                        delay, native);
}

static void sniff_sleep(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    if (connection->link->mode_flags & 4) {
        if (!(sniff->state & SNIFF_STOPPING))
            goto invalid;
    } else if (connection->mode) {
        if (active_sniff_links == 1) {
            if (sniff->state & TRANSITION) {
                schedule_next(connection, false);
            } else {
                schedule_next(connection, true);
                radio_idle_set_deadline(sniff->wake_instant - IDLE_MARGIN);
            }
        } else if (active_sniff_links == 2) {
            if (!primary_sniff || !secondary_sniff)
                goto invalid;
            SniffConnection *first = primary_sniff->sniff;
            SniffConnection *second = secondary_sniff->sniff;
            if ((first->state | second->state) & TRANSITION) {
                schedule_next(connection, false);
            } else {
                schedule_next(connection, true);
                uint32_t a = first->wake_instant;
                uint32_t b = second->wake_instant;
                radio_idle_set_deadline((a <= b ? a : b) - IDLE_MARGIN);
                if (first->interval == second->interval && abs((int)(a - b)) < MINIMUM_SEPARATION)
                    sniff_exit(secondary_sniff);
            }
        }
        activity_run(NULL);
        return;
    }
    sniff_close(connection, true);
    connection->mode = 0;
    mode_change(0, connection->handle, 0);
    return;

invalid:
    cpu_assert_debug();
    for (;;) {
    }
}

static void sniff_listen(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    activity_run_for(&connection->link->activity, active_slots(sniff) + 4);
    slot_timer_set(sniff->timer, sniff_sleep, connection, active_slots(sniff));
    uint32_t clock, native;
    radio_link_clocks(connection->link, &clock, &native);
    if (clock > CLOCK_MASK + 1u - CLOCK_WRAP_GUARD)
        sniff_request_exit(connection);
    if (native > CLOCK_MASK + 1u - CLOCK_WRAP_GUARD)
        sniff_request_exit(connection);
    if (sniff->state & EXIT_PENDING) {
        sniff->state &= ~EXIT_PENDING;
        sniff->state |= LOCAL_REQUEST | SNIFF_EXTENDING;
        lmp_request(connection, opcode_only, UNSNIFF_REQUEST << 1);
    }
}

static void sniff_wake(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    radio_sniff_window(connection->link, SNIFF_START);
    wake_primary(connection);
    activity_run(&connection->link->activity);
    if (sniff->wake_offset > 0)
        slot_timer_set(sniff->timer, sniff_listen, connection, sniff->wake_offset);
    else
        sniff_listen(connection);
}

void sniff_schedule(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (sniff->interval < MINIMUM_INTERVAL)
        return;
    if (lmp_has_esco() == 1) {
        interrupt_lock();
        if (sniff->timer != UINT8_MAX) {
            slot_timer_release(sniff->timer);
            sniff->timer = UINT8_MAX;
        }
        interrupt_unlock();
        return;
    }

    uint32_t clock, native;
    radio_link_clocks(connection->link, &clock, &native);
    if (sniff->timing & 2)
        clock ^= 1u << 26;
    int delay = sniff->offset - PREPARE_SLOTS - (int)(clock % sniff->interval);
    while (delay + PREPARE_SLOTS < sniff->interval / 2)
        delay += sniff->interval;
    sniff->wake_offset = 0;
    sniff->wake_instant = (native + delay) & CLOCK_MASK;
    slot_timer_schedule(sniff->timer, sniff_begin, connection, delay, native);
}

void sniff_accepted(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    interrupt_lock();
    if (sniff) {
        sniff->negotiations = 0;
        sniff_schedule(connection);
        connection->mode = MODE_SNIFF;
        mode_change(MODE_SNIFF, connection->handle, sniff->interval);
    }
    interrupt_unlock();
}

void sniff_stopped(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (sniff) {
        sniff->state |= SNIFF_STOPPING;
        sniff_close(connection, sniff->state & SNIFF_ACTIVE);
        connection->mode = 0;
        mode_change(0, connection->handle, 0);
    }
}
