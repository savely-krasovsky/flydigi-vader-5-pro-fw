#include "bluetooth/le_meta.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/format.h"
#include "bluetooth/le_config.h"
#include "system/fault.h"

enum { LE_META = 62, CONNECTION_UPDATE = 3 };

static const char update_fields[] = "1H222";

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

void le_update_complete(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    const LeParameters *parameters = &link->parameters;
    le_meta_event(CONNECTION_UPDATE, update_fields, le_peer_status(packet, result), link->handle,
                  parameters->interval, parameters->latency, parameters->timeout);
}

void le_update_success(LeLink *link)
{
    le_update_complete(link, NULL, LE_SUCCESS);
}
