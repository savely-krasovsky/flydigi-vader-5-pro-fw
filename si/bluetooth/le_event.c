#pragma code_seg(".text.le.procedure")

#include "bluetooth/le_event.h"
#include "reconstruction/literals.h"
#include "bluetooth/format.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/le_meta.h"
#include "bluetooth/le_config.h"
#include "bluetooth/transport.h"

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
