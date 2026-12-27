#include "bluetooth/le_adv.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_service.h"
#include "system/fault.h"
#include <string.h>

enum { HARDWARE_FAILURE = 3 };

/* Setting the local address uses two short calls within this module. */
void le_local_address(LeAddress *local, unsigned kind)
{
    local->kind = kind;
    switch (kind) {
        case LE_PUBLIC:
        case LE_PUBLIC_IDENTITY:
            memcpy(local->address, le_info.public_address, sizeof local->address);
            break;
        case LE_RANDOM:
        case LE_RANDOM_IDENTITY:
            memcpy(local->address, le_info.random_address, sizeof local->address);
            break;
    }
}

void le_adv_local(LeSlot *slot, LeAddress *local, unsigned kind)
{
    le_local_address(local, kind);
    le_control(slot, LE_SET_LOCAL, (unsigned)local->kind, local->address);
}

uint8_t le_adv_schedule(Advertiser *sender)
{
    const AdvParameters *params = &advertising->parameters;
    LeAdvSchedule schedule;
    schedule.channels = params->channels;
    schedule.count = 0;
    unsigned channel = 0;
    do {
        if (schedule.channels & (1u << channel))
            ++schedule.count;
    } while (++channel != 3);
    unsigned maximum = advertising->parameters.maximum;
    unsigned minimum = advertising->parameters.minimum;
    schedule.filter = params->filter;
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
