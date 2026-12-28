#ifndef SI_LE_EVENT_H
#define SI_LE_EVENT_H

#include "bluetooth/le_link.h"
#include "kernel/assert.h"

typedef enum {
    LE_SUCCESS,
    LE_REJECT,
    LE_REJECT_EXTENDED,
    LE_UNKNOWN_RESPONSE,
    LE_RESPONSE_TIMEOUT
} LeResult;

enum { LE_UNSUPPORTED_REMOTE_FEATURE = 0x1a, LE_PEER_TIMEOUT = 0x22 };

/* A rejection carries a peer status byte. A lost response has no packet
 * and is legal only when the procedure defines a timeout event. */
static inline unsigned le_peer_status(const struct LeReceive *packet, LeResult result,
                                      bool allow_timeout)
{
    switch (result) {
        case LE_SUCCESS:
            return 0;
        case LE_REJECT:
            BR23_ASSERT(packet);
            return packet->payload[1];
        case LE_REJECT_EXTENDED:
            BR23_ASSERT(packet);
            return packet->payload[2];
        case LE_UNKNOWN_RESPONSE:
            return LE_UNSUPPORTED_REMOTE_FEATURE;
        case LE_RESPONSE_TIMEOUT:
            if (allow_timeout)
                return LE_PEER_TIMEOUT;
            break;
    }
    BR23_ASSERT(false);
    return result;
}

void le_features_complete(LeLink *link, const struct LeReceive *packet, LeResult result);
void le_encryption_change(LeLink *link, const struct LeReceive *packet, uint8_t result);
void le_refresh_complete(LeLink *link, const struct LeReceive *packet, uint8_t result);
void le_connection_complete(LeLink *link, uint8_t status);

#endif
