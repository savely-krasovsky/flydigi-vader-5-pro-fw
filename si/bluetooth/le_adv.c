#include "bluetooth/le_adv.h"
#include "bluetooth/bytes.h"
#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_event.h"
#include "bluetooth/le_service.h"
#include "bluetooth/le_slot.h"
#include "system/fault.h"
#include <string.h>

enum { DISALLOWED = 12, UNKNOWN_CONNECTION = 2, HARDWARE_FAILURE = 3, ADV_TIMEOUT = 0x3c };
enum { CONNECTABLE, DIRECTED_HIGH, SCANNABLE, NONCONNECTABLE, DIRECTED_LOW };

/* HCI LE Set Advertising Parameters has no padding after its last byte. */
typedef struct {
    uint8_t minimum[2], maximum[2], mode, address_kind;
    LeAddress peer;
    uint8_t channels, filter;
} AdvParameters;

typedef struct {
    uint8_t length, bytes[31];
} AdvData;

typedef struct {
    uint8_t active;
    Advertiser *sender;
    AdvParameters parameters;
    AdvData data, response;
    uint8_t reserved[29];
} Advertising;

_Static_assert(sizeof(Advertiser) == 24 && offsetof(Advertiser, timer) == 20,
               "LE advertising context");
_Static_assert(sizeof(AdvParameters) == 15 && offsetof(AdvParameters, channels) == 13,
               "HCI advertising parameters");
_Static_assert(sizeof(Advertising) == 116 && offsetof(Advertising, sender) == 4 &&
                   offsetof(Advertising, data) == 23 && offsetof(Advertising, response) == 55,
               "LE advertising state");

static Advertising *advertising;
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

static void le_directed_timeout(void *context)
{
    if (context) {
        le_adv_disable();
        le_connection_complete(NULL, ADV_TIMEOUT);
    }
}

static void le_directed_peer(Advertiser *sender)
{
    if (!advertising) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    const AdvParameters *params = &advertising->parameters;
    if (params->mode != DIRECTED_HIGH && params->mode != DIRECTED_LOW)
        return;
    sender->peer = params->peer;
    bt_format_address(sender->peer.address);
    if (!advertising) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    unsigned local = advertising->parameters.address_kind;
    if (local == 2 || local == 3)
        sender->peer.kind = local;
    le_control(sender->slot, LE_SET_PEER, (unsigned)sender->peer.kind, sender->peer.address);
    le_control(sender->slot, LE_SET_FILTER_ADDRESS, (unsigned)sender->peer.kind,
               sender->peer.address);
}

static void le_local_address(LeAddress *local, unsigned kind)
{
    local->kind = kind;
    switch (kind) {
        case 0:
        case 2:
            memcpy(local->address, le_info.public_address, sizeof local->address);
            break;
        case 1:
        case 3:
            memcpy(local->address, le_info.random_address, sizeof local->address);
            break;
    }
}

static void le_adv_local(LeSlot *slot, LeAddress *local, unsigned kind)
{
    le_local_address(local, kind);
    le_control(slot, LE_SET_LOCAL, (unsigned)local->kind, local->address);
}

static uint8_t le_adv_schedule(Advertiser *sender)
{
    const AdvParameters *params = &advertising->parameters;
    LeAdvSchedule schedule;
    schedule.channels = params->channels;
    schedule.count = 0;
    for (unsigned i = 0; i < 3; ++i)
        if (schedule.channels & (1u << i))
            ++schedule.count;
    schedule.filter = params->filter;
    unsigned minimum = bt_read16(params->minimum, 0);
    unsigned maximum = bt_read16(params->maximum, 0);
    switch (params->mode) {
        case CONNECTABLE:
            schedule.interval = maximum;
            schedule.spacing = 2;
            schedule.type = ADV_IND;
            break;
        case DIRECTED_HIGH:
            schedule.interval = 6;
            schedule.spacing = 2;
            schedule.type = ADV_DIRECT_IND;
            schedule.filter = 0;
            sender->timer = le_timer_start(1280, le_directed_timeout);
            if (!sender->timer) {
                cpu_assert_debug();
                for (;;) {
                }
            }
            le_timer_bind(sender->timer, sender);
            le_directed_peer(sender);
            break;
        case SCANNABLE:
            schedule.interval = maximum > 160 ? maximum : 160;
            schedule.spacing = 2;
            schedule.type = ADV_SCAN_IND;
            break;
        case NONCONNECTABLE:
            schedule.interval = maximum;
            schedule.spacing = 1;
            schedule.type = ADV_NONCONN_IND;
            break;
        case DIRECTED_LOW:
            schedule.interval = minimum;
            schedule.spacing = 3;
            schedule.type = ADV_DIRECT_IND;
            schedule.filter = 0;
            le_directed_peer(sender);
            break;
    }
    if (!advertising) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    le_adv_local(sender->slot, &sender->local, advertising->parameters.address_kind);
    le_control(sender->slot, LE_LOAD_ADV_DATA, (const uint8_t *)&advertising->data);
    le_control(sender->slot, LE_LOAD_SCAN_RESPONSE, (const uint8_t *)&advertising->response);
    return le_adv_start(sender->slot, &schedule) ? HARDWARE_FAILURE : 0;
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
