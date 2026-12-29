#include "sdk/btctrler/le_connection.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btctrler/controller_port.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/le_adv.h"
#include "sdk/btctrler/le_adv_radio.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_length.h"
#include "sdk/btctrler/le_meta.h"
#include "sdk/btctrler/le_service.h"
#include "sdk/btctrler/le_watchdog.h"
#include "kernel/assert.h"
#include <string.h>

int le_adv_disable(void)
{
    if (!advertising)
        return 0;
    Advertiser *sender = advertising->sender;
    if (!sender)
        return HCI_UNKNOWN_CONNECTION;
    if (sender->slot)
        le_slot_close(sender->slot);
    if (sender->timer) {
        le_timer_cancel(sender->timer);
        sender->timer = 0;
    }
    le_free(sender);
    /* RAM starts at address zero, so that these two stores do no harm if
     * advertising has ended meanwhile. */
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
    if (link) {
        const LeParameters *parameters = &link->parameters;
        le_meta_event(LE_META_CONNECTION_COMPLETE, connection_fields, status, link->handle,
                      link->role, link->peer.kind, link->peer.address, parameters->interval,
                      parameters->latency, parameters->timeout, link->accuracy);
    } else {
        uint8_t address[BT_ADDRESS_BYTES] = {0};
        le_meta_event(LE_META_CONNECTION_COMPLETE, connection_fields, status, 0, 0, 0, address, 0,
                      0, 0, 0);
    }
}

void le_peripheral_connected(LeLink *link, struct LeReceive *packet)
{
    enum { INITIAL_PEER_TX = 64 };
    if ((packet->header & LE_TYPE) != CONNECT_IND)
        return;
    /* The connection keeps the slot and both DMA banks. */
    advertising->sender->slot = NULL;
    le_adv_disable();

    unsigned index;
    for (index = 0; index < LE_HANDLES; ++index) {
        if (!(le_layer.handles & (1u << index))) {
            le_layer.handles |= 1u << index;
            break;
        }
    }
    BR23_ASSERT(index < LE_HANDLES);
    link->handle = LE_HANDLE_BASE | index;
    LeDataLength *length = &link->length;
    length->local_tx = le_initial_tx_octets;
    length->local_rx = LE_MAX_PAYLOAD;
    length->local_tx_time = le_initial_tx_time;
    length->local_rx_time = LE_MAX_TIME_US;
    length->peer_tx = INITIAL_PEER_TX;
    length->peer_rx = LE_MIN_PAYLOAD;
    length->peer_tx_time = LE_MIN_TIME_US;
    length->peer_rx_time = LE_MIN_TIME_US;
    le_negotiate_length(link);

    /* This is decremented here as it is when a link closes. It only tells
     * whether it is zero. The bitmap and the list have the links. */
    --le_layer.count;
    le_add_tail(&link->entry, &le_layer.links);
    if ((packet->header & LE_TYPE) == SCAN_REQ)
        return;
    link->supervision_timer =
        le_timer_start(link->parameters.timeout * LE_TIMEOUT_MS, le_supervision_expired);
    BR23_ASSERT(link->supervision_timer);
    le_timer_bind(link->supervision_timer, link);
    le_connection_complete(link, 0);
}
