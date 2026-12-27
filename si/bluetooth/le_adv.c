#include "bluetooth/le_adv.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_event.h"
#include "system/fault.h"

enum { ADV_TIMEOUT = 0x3c };

Advertising *advertising;
const LeCallbacks advertiser_callbacks = {.received = le_adv_received};

LeSlot *le_advertising_slot(void)
{
    return advertising && advertising->sender ? advertising->sender->slot : NULL;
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
