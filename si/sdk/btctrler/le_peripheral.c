#include "sdk/btctrler/le_peripheral.h"
#include "include_lib/btctrler/bytes.h"
#include "sdk/btctrler/le_adv.h"
#include "sdk/btctrler/le_adv_radio.h"
#include "sdk/btctrler/le_callbacks.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_control.h"
#include "sdk/btctrler/le_disconnect.h"
#include "sdk/btctrler/le_service.h"
#include "sdk/btctrler/le_watchdog.h"
#include "sdk/btctrler/le_worker.h"
#include <string.h>

const uint16_t sleep_accuracy_ppm[] = {500, 250, 150, 100, 75, 50, 30, 20};

static LeLink *begin_connection(Advertiser *sender, const struct LeReceive *packet,
                                unsigned address_kind)
{
    LeSlot *slot = sender->slot;
    LeLink *link = le_alloc_checked(sizeof *link);
    link->slot = slot;
    memcpy(&link->local, &sender->local, sizeof link->local);
    link->peer.kind = address_kind;
    memcpy(link->peer.address, packet->payload, BT_ADDRESS_BYTES);
    link->role = LE_ROLE_PERIPHERAL;
    /* CONNECT_IND has the addresses of both sides and then LLData, the part
     * of LeParameters before the widening. */
    memcpy(&link->parameters, packet->payload + 2 * BT_ADDRESS_BYTES,
           offsetof(LeParameters, widening));
    link->parameters.widening = le_window_widening(&link->parameters);
    le_control(link->slot, LE_ENTER_CONNECTION, &link->parameters);
    link->on_receive.previous = link->on_receive.next = &link->on_receive;
    link->on_event.previous = link->on_event.next = &link->on_event;
    link->outstanding.previous = link->outstanding.next = &link->outstanding;
    link->after_event.previous = link->after_event.next = &link->after_event;
    link->state = LE_ESTABLISHING;
    le_set_callbacks(link->slot->radio, link, &le_link_callbacks);
    le_after_event(link, le_connection_failed, LE_ESTABLISHMENT_EVENTS);
    return link;
}

void le_adv_received(void *context, struct LeReceive *packet)
{
    Advertiser *sender = context;
    unsigned kind = packet->header & LE_TYPE;
    if (kind == SCAN_REQ) {
        le_filter_request(packet);
        if (!le_request_rejected)
            le_control(sender->slot, LE_ACCEPT_REQUEST, packet, 0u);
    } else if (kind == CONNECT_IND) {
        LeLink *link = begin_connection(sender, packet, packet->tx_random);
        le_filter_request(packet);
        if (le_request_rejected) {
            le_destroy(link);
            le_start_advertiser(advertising->sender);
        } else {
            le_control(sender->slot, LE_ACCEPT_REQUEST, packet, 0u);
        }
    }
    if (le_has_content(packet))
        le_wake();
}
