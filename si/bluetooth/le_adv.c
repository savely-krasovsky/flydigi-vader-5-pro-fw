#include "bluetooth/le_adv.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_event.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_slot.h"
#include "system/fault.h"

enum { UNKNOWN_CONNECTION = 2, ADV_TIMEOUT = 0x3c };

Advertising *advertising;
const LeCallbacks advertiser_callbacks = {.received = le_adv_received};

LeSlot *le_advertising_slot(void)
{
    return advertising && advertising->sender ? advertising->sender->slot : NULL;
}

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
    advertising->sender = NULL;
    advertising->active = 0;
    le_free(advertising);
    advertising = NULL;
    return 0;
}

void le_directed_timeout(void *context)
{
    if (context) {
        le_adv_disable();
        le_connection_complete(NULL, ADV_TIMEOUT);
    }
}

uint8_t le_request_rejected;

void le_filter_request(const struct LeReceive *packet)
{
    unsigned kind = packet->header & LE_TYPE;
    if (kind != SCAN_REQ && kind != CONNECT_IND) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    le_request_rejected = 0;
    unsigned policy = advertising->parameters.filter;
    unsigned address_kind = (packet->header >> 7) & 1;
    if ((policy & 1) && kind == SCAN_REQ && !le_accepted(address_kind, packet->payload))
        le_request_rejected = 1;
    if ((policy & 2) && kind == CONNECT_IND && !le_accepted(address_kind, packet->payload))
        le_request_rejected = 1;
}

void le_adv_handoff(void)
{
    /* The connection keeps the advertising slot and both DMA banks. */
    advertising->sender->slot = NULL;
    le_adv_disable();
}
