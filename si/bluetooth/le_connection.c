/* The handoff from advertising uses short calls for both stopping the
 * advertiser and reporting the result of the new connection. */
#pragma code_seg(".text.le.connection")

#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_adv.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_length.h"
#include "bluetooth/le_meta.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_watchdog.h"
#include "system/assert.h"
#include <string.h>

enum { UNKNOWN_CONNECTION = 2 };

uint8_t le_adv_disable(void)
{
    if (!advertising)
        return 0;
    Advertiser *sender = advertising->sender;
    if (!sender)
        return UNKNOWN_CONNECTION;
    if (sender->slot)
        le_slot_close(sender->slot);
    if (sender->timer) {
        le_timer_cancel(sender->timer);
        sender->timer = 0;
    }
    le_free(sender);
    /* The controller clears the two fields before testing the pointer
     * reloaded after the sender was freed. PI32 RAM starts at zero. */
    advertising->sender = NULL;
    advertising->active = 0;
    if (advertising) {
        le_free(advertising);
        advertising = NULL;
    }
    return 0;
}

static const char connection_fields[] = "1H11A2221";

void le_connection_complete(LeLink *link, uint8_t status)
{
    enum { CONNECTION_COMPLETE = 1 };
    if (link) {
        const LeParameters *parameters = &link->parameters;
        le_meta_event(CONNECTION_COMPLETE, connection_fields, status, link->handle, link->role,
                      link->peer.kind, link->peer.address, parameters->interval,
                      parameters->latency, parameters->timeout, link->accuracy);
    } else {
        /* The BR23 SDK declares six addresses here but clears and sends
         * only the first. Keep the original 36-byte local array. */
        typedef uint8_t DeviceAddress[6];
        DeviceAddress address[6];
        memset(address, 0, sizeof *address);
        le_meta_event(CONNECTION_COMPLETE, connection_fields, status, 0, 0, 0, address[0], 0, 0, 0,
                      0);
    }
}

void le_peripheral_connected(LeLink *link, struct LeReceive *packet)
{
    enum { HANDLE_BASE = 0x50, HANDLES = 16, INITIAL_TIME = 328 };
    if ((packet->header & LE_TYPE) != CONNECT_IND)
        return;
    /* The connection keeps the slot and both DMA banks. */
    advertising->sender->slot = NULL;
    le_adv_disable();

    unsigned index;
    for (index = 0; index < HANDLES; ++index) {
        if (!(le_layer.handles & (1u << index))) {
            le_layer.handles |= 1u << index;
            break;
        }
    }
    BR23_ASSERT(index < HANDLES);
    link->handle = HANDLE_BASE | index;
    LeDataLength *length = &link->length;
    length->local_tx = le_initial_tx_octets;
    length->local_rx = LE_MAX_PAYLOAD;
    length->local_tx_time = le_initial_tx_time;
    length->local_rx_time = LE_MAX_TIME_US;
    length->peer_tx = 64;
    length->peer_rx = 27;
    length->peer_tx_time = INITIAL_TIME;
    length->peer_rx_time = INITIAL_TIME;
    le_negotiate_length(link);

    /* The factory registration path decrements this byte, just like
     * teardown. The handle bitmap and the list track ownership. */
    --le_layer.count;
    le_add_tail(&link->entry, &le_layer.links);
    if ((packet->header & LE_TYPE) == SCAN_REQ)
        return;
    link->supervision_timer = le_timer_start(link->parameters.timeout * 10, le_supervision_expired);
    BR23_ASSERT(link->supervision_timer);
    le_timer_bind(link->supervision_timer, link);
    le_connection_complete(link, 0);
}
