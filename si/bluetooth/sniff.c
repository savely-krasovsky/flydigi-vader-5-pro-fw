#include "bluetooth/sniff.h"
#include "kernel/heap.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/format.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/slots.h"
#include "bluetooth/sniff_cycle.h"
#include "bluetooth/sniff_offset.h"
#include "bluetooth/sniff_schedule.h"
#include "bluetooth/sniff_window.h"
#include "bluetooth/transport.h"
#include "kernel/fault.h"
#include <string.h>

enum {
    ALLOW_SNIFF = 4,
};

const char sniff_fields[] = "112222";
#pragma data_seg(".classic_lmp_data")
uint8_t active_sniff_links = 0;
LmpConnection *primary_sniff = NULL, *secondary_sniff = NULL;

void sniff_refused(LmpConnection *connection)
{
    connection->mode = 0;
}

void unsniff_refused(LmpConnection *connection)
{
    connection->mode = 0;
}

uint8_t sniff_allowed(LmpConnection *connection)
{
    return (connection->policy & ALLOW_SNIFF) != 0;
}

SniffConnection *sniff_open(LmpConnection *connection)
{
    if (!connection->sniff) {
        connection->sniff = malloc(sizeof *connection->sniff);
        if (!connection->sniff) {
            cpu_assert_debug();
            for (;;) {
            }
        }
        memset(connection->sniff, 0, sizeof *connection->sniff);
        connection->sniff->timer = slot_timer_allocate();
        volatile uint8_t *mode_flags = &connection->link->mode_flags;
        *mode_flags &= ~MODE_UNSNIFF_SENT;
        if (primary_sniff)
            secondary_sniff = connection;
        else
            primary_sniff = connection;
    }
    return connection->sniff;
}

void sniff_close(LmpConnection *connection, bool resume)
{
    SniffConnection *sniff = connection->sniff;
    if (!sniff)
        return;
    radio_idle_disable();
    interrupt_lock();
    if (sniff->state & SNIFF_ACTIVE) {
        sniff->state &= ~SNIFF_ACTIVE;
        --active_sniff_links;
    }
    radio_sniff_window(connection->link, SNIFF_END);
    if (sniff->timer != UINT8_MAX)
        slot_timer_release(sniff->timer);
    free(sniff);
    connection->sniff = NULL;
    if (primary_sniff == connection) {
        primary_sniff = secondary_sniff;
        secondary_sniff = NULL;
    } else if (secondary_sniff == connection) {
        secondary_sniff = NULL;
    }
    radio_idle_set_deadline(0);
    activity_enable(&connection->link->activity, true);
    if (resume)
        activity_run_for(&connection->link->activity, 64);
    interrupt_unlock();
}

void sniff_stopped(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (sniff) {
        sniff->state |= SNIFF_STOPPING;
        if (sniff->state & SNIFF_ACTIVE)
            sniff_close(connection, true);
        else
            sniff_close(connection, false);
        connection->mode = 0;
        mode_change(0, connection->handle, 0);
    }
}

void sniff_detach(LmpConnection *connection)
{
    if (connection->mode == MODE_SNIFF) {
        connection->mode = 0;
        mode_change(0, connection->handle, 0);
    }
    sniff_close(connection, true);
}

void sniff_peer_exit(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (!sniff)
        return;
    if (!connection->role) {
        sniff->state |= SNIFF_STOPPING;
        lmp_response(connection, "S11", LMP_ACCEPTED, UNSNIFF_REQUEST);
    } else {
        lmp_response(connection, "11", LMP_ACCEPTED, UNSNIFF_REQUEST);
        if (sniff->state & SNIFF_ACTIVE)
            sniff_close(connection, true);
        else
            sniff_close(connection, false);
        connection->mode = 0;
        mode_change(0, connection->handle, 0);
    }
}

void sniff_request(LmpConnection *connection, uint16_t interval, uint16_t attempts,
                   uint16_t timeout)
{
    if (!connection || !connection->link)
        return;
    if (!sniff_allowed(connection)) {
        lmp_emit_event(HCI_MODE_CHANGE, "1212", HCI_COMMAND_DISALLOWED, connection->handle,
                       connection->mode, 0);
        return;
    }
    if (connection->mode == MODE_SNIFF || connection->state & DETACH_SENT) {
        mode_change(connection->mode, connection->handle, 0);
        return;
    }

    SniffConnection *sniff = sniff_open(connection);
    sniff->negotiations = 0;
    sniff->timing = (radio_link_clock(connection->link) >> 25) & 2;
    sniff->interval = interval >= 800 ? 800 : interval;
    sniff->offset = 0;
    sniff->attempts = attempts;
    sniff->timeout = timeout;
    /* The clock read may have changed which window is current. */
    if (!sniff_primary(connection) &&
        primary_sniff->sniff->interval == connection->sniff->interval) {
        unsigned delay = sniff_separation(primary_sniff, connection);
        if (delay)
            sniff->offset = (uint16_t)(sniff->offset + delay) % sniff->interval;
    }
    sniff->state |= LOCAL_REQUEST;
    lmp_request(connection, sniff_fields, LMP_SNIFF_REQUEST, sniff->timing, sniff->offset,
                sniff->interval, sniff->attempts, sniff->timeout);
}

uint8_t sniff_primary(LmpConnection *connection)
{
    bool assigned = primary_sniff != NULL;
    bool owner = primary_sniff == connection;
    return assigned && owner;
}

void sniff_begin(void *context)
{
    LmpConnection *connection = context;
    SniffConnection *sniff = connection->sniff;
    sniff_wake_primary(connection);
    radio_sniff_window(connection->link, SNIFF_INIT);
    interrupt_lock();
    sniff->state |= SNIFF_ACTIVE;
    ++active_sniff_links;
    interrupt_unlock();
    sniff->wake_instant = (radio_native_clock() + sniff->interval) & (CLASSIC_CLOCK_WRAP - 1);
    radio_idle_enable();
    radio_sniff_window(connection->link, SNIFF_START);
    activity_enable(&connection->link->activity, false);
    activity_run(&connection->link->activity);
    uint8_t extension = sniff_extension(sniff);
    slot_timer_set(sniff->timer, sniff_sleep, connection, 2 * sniff->attempts + extension);
}
