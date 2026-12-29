#include "sdk/btctrler/sniff_offset.h"
#include "include_lib/btctrler/format.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/sniff_schedule.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"
#include <stdlib.h>

/* Anchors of two links closer than COLLISION_SLOTS are moved SEPARATION_SLOTS apart. */
enum { COLLISION_SLOTS = 36, SEPARATION_SLOTS = 64 };
enum { MAX_NEGOTIATIONS = 4 };

/* The parameters of LMP_sniff_req, in slots. */
typedef struct __attribute__((packed)) {
    uint8_t timing;
    uint16_t offset, interval, attempts, timeout;
} SniffRequest;

_Static_assert(sizeof(SniffRequest) == 9 && offsetof(SniffRequest, offset) == 1 &&
                   offsetof(SniffRequest, timeout) == 7,
               "LMP sniff request");

uint16_t sniff_next(LmpConnection *connection)
{
    if (!connection->sniff) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    uint32_t native;
    return sniff_remaining(connection, &native);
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
    if (distance >= COLLISION_SLOTS)
        return 0;
    /* Target the first anchor plus the desired gap, wrapping if necessary. */
    if (first_anchor + SEPARATION_SLOTS > second_anchor)
        return first_anchor + SEPARATION_SLOTS - second_anchor;
    return SEPARATION_SLOTS - second_anchor + first_anchor + window->interval;
}

void sniff_peer_request(LmpConnection *connection, const uint8_t *parameters)
{
    SniffConnection *sniff = connection->sniff;
    if (sniff) {
        /* Only a proposal from the transaction initiator can supersede this one. */
        bool local = connection->transaction == connection->role;
        if ((sniff->state & LOCAL_REQUEST) ? !local : local) {
            lmp_reject(connection, LMP_SNIFF_REQUEST, HCI_COMMAND_DISALLOWED);
            return;
        }
    }
    if (connection->mode == MODE_SNIFF)
        return;
    sniff = sniff_open(connection);
    const SniffRequest *request = (const SniffRequest *)parameters;
    uint8_t timing = request->timing;
    uint16_t offset = request->offset;
    uint16_t interval = request->interval;
    uint16_t attempts = request->attempts;
    uint16_t timeout = request->timeout;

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
        lmp_accept(connection, LMP_SNIFF_REQUEST);
        sniff_schedule(connection);
        connection->mode = MODE_SNIFF;
        uint16_t agreed_interval = sniff->interval;
        mode_change(connection->mode, connection->handle, agreed_interval);
    } else if (++sniff->negotiations >= MAX_NEGOTIATIONS) {
        sniff_close(connection, true);
        lmp_reject(connection, LMP_SNIFF_REQUEST, HCI_UNSUPPORTED_PARAMETER);
    } else {
        lmp_response(connection, sniff_fields, LMP_SNIFF_REQUEST, timing, offset, interval,
                     attempts, timeout);
    }
}
