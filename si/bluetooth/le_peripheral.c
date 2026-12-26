#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_adv.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_callbacks.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_event.h"
#include "bluetooth/le_length.h"
#include "bluetooth/le_watchdog.h"
#include "bluetooth/le_worker.h"
#include "system/fault.h"
#include "bluetooth/le_disconnect.h"
#include "bluetooth/le_service.h"
#include <string.h>

const uint16_t sleep_accuracy_ppm[] = {500, 250, 150, 100, 75, 50, 30, 20};

uint16_t le_window_widening(const LeParameters *parameters)
{
    unsigned ppm = sleep_accuracy_ppm[parameters->hop_and_accuracy >> 5];
    unsigned uncertainty = (500 + ppm) * parameters->interval * (1u + parameters->latency);
    return 2 * (uncertainty / 800 + 1);
}

static LeLink *begin_connection(Advertiser *sender, const struct LeReceive *packet)
{
    enum { ADDRESS_BYTES = 6, PERIPHERAL = 1, ESTABLISHMENT_EVENTS = 6 };
    LeSlot *slot = sender->slot;
    LeLink *link = le_alloc_checked(sizeof *link);
    link->slot = slot;
    link->local = sender->local;
    link->peer.kind = (packet->header >> 7) & 1;
    memcpy(link->peer.address, packet->payload, ADDRESS_BYTES);
    link->role = PERIPHERAL;
    /* CONNECT_IND carries InitA, AdvA and the 22-byte LLData field.
     * Widening is calculated locally, after the last byte on the wire. */
    memcpy(&link->parameters, packet->payload + 2 * ADDRESS_BYTES,
           offsetof(LeParameters, widening));
    link->parameters.widening = le_window_widening(&link->parameters);
    le_control(link->slot, LE_ENTER_CONNECTION, &link->parameters);
    link->on_receive.previous = link->on_receive.next = &link->on_receive;
    link->on_event.previous = link->on_event.next = &link->on_event;
    link->outstanding.previous = link->outstanding.next = &link->outstanding;
    link->after_event.previous = link->after_event.next = &link->after_event;
    link->state = LE_ESTABLISHING;
    le_set_callbacks(link->slot->radio, link, &le_link_callbacks);
    le_after_event(link, le_connection_failed, ESTABLISHMENT_EVENTS);
    return link;
}

void le_adv_received(void *context, struct LeReceive *packet)
{
    Advertiser *sender = context;
    unsigned kind = packet->header & LE_TYPE;
    LeLink *link = NULL;
    if (kind == CONNECT_IND)
        link = begin_connection(sender, packet);
    if (kind == SCAN_REQ || kind == CONNECT_IND) {
        le_filter_request(packet);
        if (!le_request_rejected) {
            le_control(sender->slot, LE_ACCEPT_REQUEST, packet, 0u);
        } else if (link) {
            le_destroy(link);
            le_adv_restart();
        }
    }
    if (((packet->header >> LE_LLID_SHIFT) & 3) != 1 || packet->length)
        le_wake();
}

void le_peripheral_connected(LeLink *link, struct LeReceive *packet)
{
    enum { HANDLE_BASE = 0x50, HANDLES = 16, MAX_TIME = 2120, INITIAL_TIME = 328 };
    if ((packet->header & LE_TYPE) != CONNECT_IND)
        return;
    le_adv_handoff();

    unsigned index = 0;
    while (index < HANDLES && (le_layer.handles & (1u << index)))
        ++index;
    if (index == HANDLES) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    le_layer.handles |= 1u << index;
    link->handle = HANDLE_BASE | index;
    LeDataLength *length = &link->length;
    length->local_tx = le_default_length.max_octets;
    length->local_rx = LE_MAX_PAYLOAD;
    length->local_tx_time = le_default_length.max_time;
    length->local_rx_time = MAX_TIME;
    length->peer_tx = 64;
    length->peer_rx = 27;
    length->peer_tx_time = length->peer_rx_time = INITIAL_TIME;
    le_negotiate_length(link);

    /* The factory registration path decrements this byte, just like
     * teardown. The handle bitmap and the list track ownership. */
    --le_layer.count;
    le_add_tail(&link->entry, &le_layer.links);
    if ((packet->header & LE_TYPE) == SCAN_REQ)
        return;
    link->supervision_timer = le_timer_start(link->parameters.timeout * 10, le_supervision_expired);
    if (!link->supervision_timer) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    le_timer_bind(link->supervision_timer, link);
    le_connection_complete(link, 0);
}
