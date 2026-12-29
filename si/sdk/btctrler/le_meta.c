#include "sdk/btctrler/le_meta.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/le_config.h"
#include "kernel/assert.h"

static const char update_fields[] = "1H222";

int le_meta_event(int subevent, const char *format, ...)
{
    /* The code, the length and the subevent. */
    enum { HEADER = 3 };
    /* The mask of the events that LE has as a whole. */
    enum { LE_META_BYTE = 7, LE_META_BIT = 1 << 5 };
    if (!(hci_info.event_mask[LE_META_BYTE] & LE_META_BIT))
        return 0;
    int bit = subevent - 1;
    if (!(le_info.event_mask[bit / 8] & (1 << (bit & 7))))
        return 0;

    va_list args;
    va_start(args, format);
    unsigned length = packet_size(format, args);
    va_end(args);
    uint8_t *event = packet_alloc(le_layer.events, length + HEADER);
    BR23_ASSERT(event);
    event[1] = length + 1;
    event[0] = HCI_EVENT_LE_META;
    event[2] = subevent;
    va_start(args, format);
    packet_encode(event + HEADER, format, args);
    va_end(args);
    packet_push(event);
    worker_wake(&le_layer.worker);
    return 1;
}

void le_update_complete(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    const LeParameters *parameters = &link->parameters;
    le_meta_event(LE_META_CONNECTION_UPDATE, update_fields, le_peer_status(packet, result, false),
                  link->handle, parameters->interval, parameters->latency, parameters->timeout);
}

void le_update_success(LeLink *link)
{
    le_update_complete(link, NULL, LE_SUCCESS);
}
