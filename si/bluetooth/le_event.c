#include "bluetooth/le_event.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/format.h"
#include "bluetooth/le_config.h"
#include "bluetooth/transport.h"
#include "system/fault.h"

enum {
    DISCONNECTION_COMPLETE = 5,
    ENCRYPTION_CHANGE = 8,
    KEY_REFRESH_COMPLETE = 48,
    LE_META = 62,
    CONNECTION_UPDATE = 3,
    READ_REMOTE_FEATURES = 4
};

enum { UNSUPPORTED_REMOTE_FEATURE = 0x1a, RESPONSE_TIMEOUT = 0x22, FAILED_TO_ESTABLISH = 0x3e };

static const char update_fields[] = "1H222";
static const char remote_feature_fields[] = "1Hc08";
static const char refresh_fields[] = "1H";

int le_meta_event(int subevent, const char *format, ...)
{
    if (!(hci_info.event_mask[7] & (1 << 5)))
        return 0;
    int bit = subevent - 1;
    if (!(le_info.event_mask[bit / 8] & (1 << (bit & 7))))
        return 0;

    va_list args;
    va_start(args, format);
    unsigned length = packet_size(format, args);
    va_end(args);
    uint8_t *event = packet_alloc(le_layer.events, length + 3);
    if (!event) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    event[0] = LE_META;
    event[1] = length + 1;
    event[2] = subevent;
    va_start(args, format);
    packet_encode(event + 3, format, args);
    va_end(args);
    packet_push(event);
    worker_wake(&le_layer.worker);
    return 1;
}

static unsigned procedure_status(const struct LeReceive *packet, LeResult result)
{
    switch (result) {
        case LE_SUCCESS:
            return 0;
        case LE_REJECT:
            if (packet)
                return packet->payload[1];
            break;
        case LE_REJECT_EXTENDED:
            if (packet)
                return packet->payload[2];
            break;
        case LE_UNKNOWN_RESPONSE:
            return UNSUPPORTED_REMOTE_FEATURE;
        case LE_RESPONSE_TIMEOUT:
            return RESPONSE_TIMEOUT;
    }
    cpu_assert_debug();
    for (;;) {
    }
}

void le_update_complete(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    if (result > LE_UNKNOWN_RESPONSE) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    const LeParameters *parameters = &link->parameters;
    le_meta_event(CONNECTION_UPDATE, update_fields, procedure_status(packet, result), link->handle,
                  parameters->interval, parameters->latency, parameters->timeout);
}

void le_update_success(LeLink *link)
{
    le_update_complete(link, NULL, LE_SUCCESS);
}

void le_features_complete(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    if (result != LE_SUCCESS && result != LE_UNKNOWN_RESPONSE) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    le_meta_event(READ_REMOTE_FEATURES, remote_feature_fields, procedure_status(packet, result),
                  link->handle, packet ? packet->payload + 1 : NULL);
}

void le_encryption_change(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    if (!hci_info.secure_connections)
        hci_event(ENCRYPTION_CHANGE, status_fields, procedure_status(packet, result), link->handle,
                  !!link->encrypted);
}

void le_refresh_complete(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    hci_event(KEY_REFRESH_COMPLETE, refresh_fields, procedure_status(packet, result), link->handle);
}

void le_disconnect_complete(unsigned handle, uint8_t reason)
{
    hci_event(DISCONNECTION_COMPLETE, status_fields, 0, handle, reason);
}

void le_disconnected(LeLink *link, uint8_t reason)
{
    enum { DISCONNECTED = 8 };
    if (link->state == DISCONNECTED)
        return;
    uint8_t handle = link->handle;
    link->state = DISCONNECTED;
    worker_wake(&le_layer.worker);
    le_disconnect_complete(handle, reason);
}

void le_connection_failed(LeLink *link)
{
    le_disconnected(link, FAILED_TO_ESTABLISH);
}

static const char connection_fields[] = "1H11A2221";

void le_connection_complete(LeLink *link, uint8_t status)
{
    enum { CONNECTION_COMPLETE = 1 };
    if (link) {
        const LeParameters *parameters = &link->parameters;
        le_meta_event(CONNECTION_COMPLETE, connection_fields, status, link->handle, link->role,
                      link->peer.kind, link->peer.address, parameters->interval,
                      parameters->latency, parameters->timeout, link->accuracy);
    } else {
        uint8_t address[6] = {0};
        le_meta_event(CONNECTION_COMPLETE, connection_fields, status, 0, 0, 0, address, 0, 0, 0, 0);
    }
}
