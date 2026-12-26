#include "bluetooth/le_adv.h"
#include "bluetooth/bytes.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_service.h"
#include "system/fault.h"
#include <string.h>

enum { HARDWARE_FAILURE = 3 };

static void le_directed_peer(Advertiser *sender)
{
    if (!advertising)
        goto missing;
    const AdvParameters *params = &advertising->parameters;
    if (params->mode != LE_ADV_DIRECTED_HIGH && params->mode != LE_ADV_DIRECTED_LOW)
        return;
    sender->peer.kind = params->peer.kind;
    memcpy(sender->peer.address, params->peer.address, sizeof sender->peer.address);
    bt_format_address(sender->peer.address);
    if (!advertising)
        goto missing;
    unsigned local = advertising->parameters.address_kind;
    if (local >= LE_PUBLIC_IDENTITY && local <= LE_RANDOM_IDENTITY)
        sender->peer.kind = local;
    le_control(sender->slot, LE_SET_PEER, (unsigned)sender->peer.kind, sender->peer.address);
    le_control(sender->slot, LE_SET_FILTER_ADDRESS, (unsigned)sender->peer.kind,
               sender->peer.address);
    return;

missing:
    cpu_assert_debug();
    for (;;) {
    }
}

uint8_t le_adv_schedule(Advertiser *sender)
{
    const AdvParameters *params = &advertising->parameters;
    LeAdvSchedule schedule;
    schedule.channels = params->channels;
    schedule.count = 0;
    for (unsigned i = 0; i < 3; ++i)
        if (schedule.channels & (1u << i))
            ++schedule.count;
    schedule.filter = params->filter;
    unsigned minimum = advertising->parameters.minimum;
    unsigned maximum = advertising->parameters.maximum;
    switch (params->mode) {
        case LE_ADV_CONNECTABLE:
            schedule.interval = maximum;
            schedule.spacing = 2;
            schedule.type = ADV_IND;
            break;
        case LE_ADV_DIRECTED_HIGH:
            schedule.interval = 6;
            schedule.spacing = 2;
            schedule.type = ADV_DIRECT_IND;
            schedule.filter = 0;
            sender->timer = le_timer_start(1280, le_directed_timeout);
            if (!sender->timer)
                goto failed;
            le_timer_bind(sender->timer, sender);
            le_directed_peer(sender);
            break;
        case LE_ADV_SCANNABLE:
            schedule.interval = maximum > 160 ? maximum : 160;
            schedule.spacing = 2;
            schedule.type = ADV_SCAN_IND;
            break;
        case LE_ADV_NONCONNECTABLE:
            schedule.interval = maximum;
            schedule.spacing = 1;
            schedule.type = ADV_NONCONN_IND;
            break;
        case LE_ADV_DIRECTED_LOW:
            schedule.interval = minimum;
            schedule.spacing = 3;
            schedule.type = ADV_DIRECT_IND;
            schedule.filter = 0;
            le_directed_peer(sender);
            break;
    }
    if (!advertising)
        goto failed;
    le_adv_local(sender->slot, &sender->local, advertising->parameters.address_kind);
    /* Each controller command gets a snapshot of the HCI data record. */
    AdvData payload = advertising->data;
    le_control(sender->slot, LE_LOAD_ADV_DATA, (const uint8_t *)&payload);
    payload = advertising->response;
    le_control(sender->slot, LE_LOAD_SCAN_RESPONSE, (const uint8_t *)&payload);
    return le_adv_start(sender->slot, &schedule) ? HARDWARE_FAILURE : 0;

failed:
    cpu_assert_debug();
    for (;;) {
    }
}
