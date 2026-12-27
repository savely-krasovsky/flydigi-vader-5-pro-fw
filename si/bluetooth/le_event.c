#include "bluetooth/le_event.h"
#include "reconstruction/literals.h"
#include "bluetooth/format.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/le_meta.h"
#include "bluetooth/le_config.h"
#include "bluetooth/transport.h"
#include <string.h>

enum { ENCRYPTION_CHANGE = 8, KEY_REFRESH_COMPLETE = 48, READ_REMOTE_FEATURES = 4 };

const char remote_feature_fields[] = "1Hc08";

void le_features_complete(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    unsigned status;
    switch (result) {
        case LE_SUCCESS:
            status = 0;
            break;
        case LE_UNKNOWN_RESPONSE:
            status = LE_UNSUPPORTED_REMOTE_FEATURE;
            break;
        default:
            BR23_ASSERT(false);
            status = result;
            break;
    }
    if (!packet)
        le_meta_event(READ_REMOTE_FEATURES, remote_feature_fields, status, link->handle, NULL);
    else
        le_meta_event(READ_REMOTE_FEATURES, remote_feature_fields, status, link->handle,
                      packet->payload + 1);
}

void le_encryption_change(LeLink *link, const struct LeReceive *packet, uint8_t result)
{
    if (!hci_info.secure_connections)
        hci_event(ENCRYPTION_CHANGE, literals.status_fields, le_peer_status(packet, result, true),
                  link->handle, !!link->encrypted);
}

void le_refresh_complete(LeLink *link, const struct LeReceive *packet, uint8_t result)
{
    hci_event(KEY_REFRESH_COMPLETE, literals.byte_handle_fields,
              le_peer_status(packet, result, true), link->handle);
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
        /* The BR23 SDK declares six addresses here but clears and sends
         * only the first. Keep the original 36-byte local array. */
        typedef uint8_t DeviceAddress[6];
        DeviceAddress address[6];
        memset(address, 0, sizeof *address);
        le_meta_event(CONNECTION_COMPLETE, connection_fields, status, 0, 0, 0, address[0], 0, 0, 0,
                      0);
    }
}
