#include "bluetooth/sniff_schedule.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/transport.h"
#include "reconstruction/catalog.h"

void sniff_request(LmpConnection *connection, uint16_t interval, uint16_t attempts,
                   uint16_t timeout)
{
    if (!connection || !connection->link)
        return;
    if (!sniff_allowed(connection)) {
        lmp_emit_event(HCI_MODE_CHANGE, catalog.literals.mode_fields, HCI_COMMAND_DISALLOWED,
                       connection->handle, connection->mode, 0);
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
    lmp_request(connection, catalog.sniff_fields, LMP_SNIFF_REQUEST, sniff->timing, sniff->offset,
                sniff->interval, sniff->attempts, sniff->timeout);
}
