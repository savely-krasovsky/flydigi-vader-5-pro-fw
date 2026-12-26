#include "bluetooth/sniff.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/sniff_window.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/commands.h"
#include "bluetooth/slot_timer.h"
#include "bluetooth/transport.h"
#include "system/fault.h"
#include "system/heap.h"
#include <stdlib.h>
#include <string.h>

enum {
    ALLOW_SNIFF = 4,
    MODE_SNIFF = 2,
    MODE_CHANGE = 20,
    COMMAND_DISALLOWED = 12,
    DETACHED = 4,
    SNIFF_REQUEST = 23,
    UNSNIFF_REQUEST = 24,
    SNIFF_ACTIVE = 1,
    LOCAL_REQUEST = 4,
    TRANSITION = 0x18,
    EXIT_PENDING = 0x80,
};

static const char mode_fields[] = "1212";
static const char sniff_fields[] = "112222";
static uint8_t active_sniff_links;
LmpConnection *sniff_links[BR_EDR_LINKS];

void mode_change(uint8_t mode, uint16_t handle, unsigned interval)
{
    hci_event(MODE_CHANGE, mode_fields, 0, handle, mode, interval);
}

bool sniff_primary(LmpConnection *connection)
{
    return sniff_links[0] && sniff_links[0] == connection;
}

bool sniff_allowed(LmpConnection *connection)
{
    return connection->policy & ALLOW_SNIFF;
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
        connection->link->mode_flags &= ~4u;
        sniff_links[sniff_links[0] != NULL] = connection;
    }
    return connection->sniff;
}

unsigned sniff_next(LmpConnection *connection)
{
    SniffConnection *sniff = connection->sniff;
    if (!sniff) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    uint32_t clock, native;
    radio_link_clocks(connection->link, &clock, &native);
    if (sniff->timing & 2)
        clock ^= 1u << 26;
    int remaining = sniff->offset - (int)(clock % sniff->interval);
    if (remaining < 0)
        remaining += sniff->interval;
    return (uint16_t)remaining;
}

unsigned sniff_separation(LmpConnection *first, LmpConnection *second)
{
    if (!first->sniff || !second->sniff) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    if (first->sniff->interval != second->sniff->interval)
        return 0;
    int a = sniff_next(first);
    int b = sniff_next(second);
    int interval = first->sniff->interval;
    if (abs(a - b) > interval / 2) {
        if (a <= b)
            a += interval;
        else
            b += interval;
    }
    if (abs(a - b) > 35)
        return 0;
    return (uint16_t)(a + 64 - b);
}

void sniff_request(LmpConnection *connection, unsigned interval, unsigned attempts,
                   unsigned timeout)
{
    if (!connection || !connection->link)
        return;
    if (!sniff_allowed(connection)) {
        hci_event(MODE_CHANGE, mode_fields, COMMAND_DISALLOWED, connection->handle,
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
    if (!sniff_primary(connection) && sniff_links[0]->sniff->interval == sniff->interval) {
        unsigned delay = sniff_separation(sniff_links[0], connection);
        if (delay)
            sniff->offset = (uint16_t)(sniff->offset + delay) % sniff->interval;
    }
    sniff->state |= LOCAL_REQUEST;
    lmp_request(connection, sniff_fields, SNIFF_REQUEST << 1, sniff->timing, sniff->offset,
                sniff->interval, sniff->attempts, sniff->timeout);
}

void sniff_request_exit(LmpConnection *connection)
{
    if (connection->link->link_flags & DETACHED || !connection->mode)
        return;
    SniffConnection *sniff = connection->sniff;
    if (!sniff || sniff->state & TRANSITION)
        return;
    sniff->state |= EXIT_PENDING;
    if (!(sniff->state & SNIFF_ACTIVE))
        lmp_request(connection, opcode_only, UNSNIFF_REQUEST << 1);
}

void sniff_exit(LmpConnection *connection)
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
    if (sniff_links[0] == connection) {
        sniff_links[0] = sniff_links[1];
        sniff_links[1] = NULL;
    } else if (sniff_links[1] == connection) {
        sniff_links[1] = NULL;
    }
    radio_idle_set_deadline(0);
    activity_enable(&connection->link->activity, true);
    if (resume)
        activity_run_for(&connection->link->activity, 64);
    interrupt_unlock();
}

void sniff_detach(LmpConnection *connection)
{
    if (connection->mode == MODE_SNIFF) {
        connection->mode = 0;
        mode_change(0, connection->handle, 0);
    }
    sniff_close(connection, true);
}
