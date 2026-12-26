#ifndef SI_LE_EVENT_H
#define SI_LE_EVENT_H

#include "bluetooth/le_link.h"
#include "system/fault.h"

typedef enum {
    LE_SUCCESS,
    LE_REJECT,
    LE_REJECT_EXTENDED,
    LE_UNKNOWN_RESPONSE,
    LE_RESPONSE_TIMEOUT
} LeResult;

/* A timeout has no peer status. Only procedures with an explicit
 * timeout result accept that case. */
static inline unsigned le_peer_status(const struct LeReceive *packet, LeResult result)
{
    enum { UNSUPPORTED_REMOTE_FEATURE = 0x1a };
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
        default:
            break;
    }
    cpu_assert_debug();
    for (;;) {
    }
}

void le_features_complete(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_encryption_change(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_refresh_complete(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_connection_complete(LeLink *link, uint8_t status);

#endif
