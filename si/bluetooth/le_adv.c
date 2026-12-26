#include "bluetooth/le_adv.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_event.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_slot.h"
#include "system/fault.h"
#include <string.h>

enum { DISALLOWED = 12, UNKNOWN_CONNECTION = 2, ADV_TIMEOUT = 0x3c };

Advertising *advertising;
static const LeCallbacks advertiser_callbacks = {.received = le_adv_received};

LeSlot *le_advertising_slot(void)
{
    return advertising && advertising->sender ? advertising->sender->slot : NULL;
}

static void le_adv_init(void)
{
    if (!advertising) {
        advertising = le_alloc_checked(sizeof *advertising);
        if (!advertising) {
            cpu_assert_debug();
            for (;;) {
            }
        }
    }
}

uint8_t le_adv_parameters(const uint8_t *parameters)
{
    if (!advertising)
        le_adv_init();
    if (advertising->active)
        return DISALLOWED;
    memcpy(&advertising->parameters, parameters, sizeof advertising->parameters);
    return 0;
}

static void set_data(Advertiser *sender, AdvData *data, const uint8_t *parameters,
                     LeControl command)
{
    memset(data, 0, sizeof *data);
    data->length = parameters[0];
    memcpy(data->bytes, parameters + 1, data->length);
    if (sender && sender->slot)
        le_control(sender->slot, command, parameters);
}

void le_adv_data(const uint8_t *parameters)
{
    if (!advertising)
        le_adv_init();
    set_data(advertising->sender, &advertising->data, parameters, LE_LOAD_ADV_DATA);
}

void le_scan_response(const uint8_t *parameters)
{
    if (!advertising)
        le_adv_init();
    set_data(advertising->sender, &advertising->response, parameters, LE_LOAD_SCAN_RESPONSE);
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

uint8_t le_adv_restart(void)
{
    Advertiser *sender = advertising->sender;
    sender->slot = le_slot_open();
    le_set_callbacks(sender->slot->radio, sender, &advertiser_callbacks);
    uint8_t status = le_adv_schedule(sender);
    if (!status)
        advertising->active = 1;
    return status;
}

uint8_t le_adv_enable(void)
{
    if (!advertising)
        le_adv_init();
    if (advertising->sender)
        return DISALLOWED;
    Advertiser *sender = le_alloc_checked(sizeof *sender);
    if (!sender)
        return DISALLOWED;
    advertising->sender = sender;
    return le_adv_restart();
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
