#include "sdk/btctrler/le_adv.h"
#include "include_lib/btctrler/bytes.h"
#include "include_lib/btctrler/hci_codes.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/le_adv_radio.h"
#include "sdk/btctrler/le_config.h"
#include "sdk/btctrler/le_connection.h"
#include "sdk/btctrler/le_control.h"
#include "sdk/btctrler/le_peripheral.h"
#include "sdk/btctrler/le_service.h"
#include "kernel/assert.h"
#include <string.h>

#pragma data_seg(".ble_ll_data")
Advertising *advertising = NULL;
const LeCallbacks advertiser_callbacks = {.received = le_adv_received};

void le_directed_timeout(void *context)
{
    if (context) {
        le_adv_disable();
        le_connection_complete(NULL, HCI_ADVERTISING_TIMEOUT);
    }
}

void le_directed_peer(Advertiser *sender)
{
    BR23_ASSERT(advertising);
    const AdvParameters *params = &advertising->parameters;
    if (params->mode != LE_ADV_DIRECTED_HIGH && params->mode != LE_ADV_DIRECTED_LOW)
        return;
    sender->peer.kind = params->peer.kind;
    memcpy(sender->peer.address, params->peer.address, sizeof sender->peer.address);
    bt_format_address(sender->peer.address);
    BR23_ASSERT(advertising);
    unsigned local = advertising->parameters.address_kind;
    if (local >= LE_PUBLIC_IDENTITY && local <= LE_RANDOM_IDENTITY)
        sender->peer.kind = local;
    le_control(sender->slot, LE_SET_PEER, (unsigned)sender->peer.kind, sender->peer.address);
    le_control(sender->slot, LE_SET_FILTER_ADDRESS, (unsigned)sender->peer.kind,
               sender->peer.address);
}

static void le_adv_init(void)
{
    if (!advertising) {
        advertising = le_alloc_checked(sizeof *advertising);
        BR23_ASSERT(advertising);
    }
}

int le_adv_parameters(const uint8_t *parameters)
{
    if (!advertising)
        le_adv_init();
    if (advertising->active)
        return HCI_COMMAND_DISALLOWED;
    memcpy(&advertising->parameters, parameters, sizeof advertising->parameters);
    return 0;
}

void le_adv_data(const uint8_t *parameters)
{
    if (!advertising)
        le_adv_init();
    Advertiser *sender = advertising->sender;
    memset(&advertising->data, 0, sizeof advertising->data);
    advertising->data.length = parameters[0];
    memcpy(advertising->data.bytes, parameters + 1, parameters[0]);
    if (sender && sender->slot)
        le_control(sender->slot, LE_LOAD_ADV_DATA, parameters);
}

void le_scan_response(const uint8_t *parameters)
{
    if (!advertising)
        le_adv_init();
    Advertiser *sender = advertising->sender;
    memset(&advertising->response, 0, sizeof advertising->response);
    advertising->response.length = parameters[0];
    memcpy(advertising->response.bytes, parameters + 1, parameters[0]);
    if (sender && sender->slot)
        le_control(sender->slot, LE_LOAD_SCAN_RESPONSE, parameters);
}

uint8_t le_adv_enable(void)
{
    if (!advertising)
        le_adv_init();
    if (advertising->sender)
        return HCI_COMMAND_DISALLOWED;
    Advertiser *sender = le_alloc_checked(sizeof *sender);
    if (!sender)
        return HCI_COMMAND_DISALLOWED;
    advertising->sender = sender;
    return le_start_advertiser(sender);
}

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
        default:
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
    enum { ADV_CHANNELS = LE_CHANNELS - LE_DATA_CHANNELS };
    /* In radio slots of 625 us. */
    enum { HIGH_DUTY_INTERVAL = 6, MIN_SCANNABLE_INTERVAL = 160 };
    enum { HIGH_DUTY_MS = 1280 };
    const AdvParameters *params = &advertising->parameters;
    LeAdvSchedule schedule;
    schedule.channels = params->channels;
    schedule.count = 0;
    for (unsigned i = 0; i < ADV_CHANNELS; ++i)
        if (schedule.channels & (1u << i))
            ++schedule.count;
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
            schedule.interval = HIGH_DUTY_INTERVAL;
            schedule.spacing = 2;
            schedule.type = ADV_DIRECT_IND;
            schedule.filter = 0;
            sender->timer = le_timer_start(HIGH_DUTY_MS, le_directed_timeout);
            BR23_ASSERT(sender->timer);
            le_timer_bind(sender->timer, sender);
            le_directed_peer(sender);
            break;
        case LE_ADV_SCANNABLE:
            schedule.interval = maximum > MIN_SCANNABLE_INTERVAL ? maximum : MIN_SCANNABLE_INTERVAL;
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
        default:
            break;
    }
    BR23_ASSERT(advertising);
    le_adv_local(sender->slot, &sender->local, advertising->parameters.address_kind);
    le_control(sender->slot, LE_LOAD_ADV_DATA, advertising->data);
    le_control(sender->slot, LE_LOAD_SCAN_RESPONSE, advertising->response);
    return le_adv_start(sender->slot, &schedule) ? HCI_HARDWARE_FAILURE : 0;
}
