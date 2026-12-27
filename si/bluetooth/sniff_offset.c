#include "bluetooth/sniff_schedule.h"
#include "bluetooth/transport.h"
#include "reconstruction/catalog.h"
#include "bluetooth/classic_clock.h"
#include "system/fault.h"
#include <stdlib.h>

enum { COLLISION_WINDOW = 36, TARGET_SEPARATION = 64 };

uint16_t sniff_next(LmpConnection *connection)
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
    return remaining;
}

uint16_t sniff_separation(LmpConnection *first, LmpConnection *second)
{
    /* The first window remains the reference while both clocks are sampled. */
    SniffConnection *window = first->sniff;
    if (!window || !second->sniff) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    if (window->interval != second->sniff->interval)
        return 0;
    int second_anchor, first_anchor;
    first_anchor = sniff_next(first);
    second_anchor = sniff_next(second);
    int distance = abs(first_anchor - second_anchor);
    if (distance > window->interval / 2) {
        if (first_anchor > second_anchor)
            second_anchor += window->interval;
        else
            first_anchor += window->interval;
        distance = abs(first_anchor - second_anchor);
    }
    if (distance >= COLLISION_WINDOW)
        return 0;
    /* Target the first anchor plus the desired gap, wrapping if necessary. */
    if (first_anchor + TARGET_SEPARATION > second_anchor)
        return first_anchor + TARGET_SEPARATION - second_anchor;
    return TARGET_SEPARATION - second_anchor + first_anchor + window->interval;
}

void sniff_peer_request(LmpConnection *connection, const uint8_t *parameters)
{
    enum { NOT_SUPPORTED = 17, MAX_NEGOTIATIONS = 4 };
    SniffConnection *sniff = connection->sniff;
    if (sniff) {
        /* Only a proposal from the transaction initiator can supersede this one. */
        bool local = connection->transaction == connection->role;
        if ((sniff->state & LOCAL_REQUEST) ? !local : local) {
            lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED, SNIFF_REQUEST,
                         HCI_COMMAND_DISALLOWED);
            return;
        }
    }
    if (connection->mode == MODE_SNIFF)
        return;
    sniff = sniff_open(connection);
    uint8_t timing = parameters[0];
    uint16_t offset = parameters[1] | parameters[2] << 8;
    uint16_t interval = parameters[3] | parameters[4] << 8;
    uint16_t attempts = parameters[5] | parameters[6] << 8;
    uint16_t timeout = parameters[7] | parameters[8] << 8;

    /* Compare the previous proposals before committing the new parameters. */
    uint16_t delay = 0;
    if (!sniff_primary(connection) && primary_sniff->sniff->interval == interval)
        delay = sniff_separation(primary_sniff, connection);
    if (delay)
        offset = (uint16_t)(offset + delay) % interval;
    sniff->timing = timing;
    sniff->offset = offset;
    sniff->interval = interval;
    sniff->attempts = attempts;
    sniff->timeout = timeout;
    if (delay == 0) {
        sniff->negotiations = 0;
        lmp_response(connection, catalog.literals.opcode_reason, LMP_ACCEPTED, SNIFF_REQUEST);
        sniff_schedule(connection);
        connection->mode = MODE_SNIFF;
        uint16_t agreed_interval = sniff->interval;
        mode_change(connection->mode, connection->handle, agreed_interval);
    } else if (++sniff->negotiations >= MAX_NEGOTIATIONS) {
        sniff_close(connection, true);
        lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED, SNIFF_REQUEST,
                     NOT_SUPPORTED);
    } else {
        lmp_response(connection, catalog.sniff_fields, LMP_SNIFF_REQUEST, timing, offset, interval,
                     attempts, timeout);
    }
}
