#include "sdk/btctrler/le_event.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_command.h"
#include "sdk/btctrler/le_meta.h"
#include "sdk/btctrler/transport.h"

void le_features_complete(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    unsigned status;
    switch (result) {
        case LE_SUCCESS:
            status = 0;
            break;
        case LE_UNKNOWN_RESPONSE:
            status = HCI_UNSUPPORTED_REMOTE_FEATURE;
            break;
        default:
            BR23_ASSERT(false);
            status = result;
            break;
    }
    if (!packet)
        le_meta_event(LE_META_REMOTE_FEATURES, remote_feature_fields, status, link->handle, NULL);
    else
        le_meta_event(LE_META_REMOTE_FEATURES, remote_feature_fields, status, link->handle,
                      packet->payload + 1);
}

void le_encryption_change(LeLink *link, const struct LeReceive *packet, uint8_t result)
{
    if (!hci_info.secure_connections)
        hci_event(HCI_EVENT_ENCRYPTION_CHANGE, "1H1", le_peer_status(packet, result, true),
                  link->handle, !!link->encrypted);
}

void le_refresh_complete(LeLink *link, const struct LeReceive *packet, uint8_t result)
{
    hci_event(HCI_EVENT_KEY_REFRESH, "1H", le_peer_status(packet, result, true), link->handle);
}
