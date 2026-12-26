#include "bluetooth/le_event.h"
#include "reconstruction/literals.h"
#include "bluetooth/format.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/le_meta.h"
#include "bluetooth/le_config.h"
#include "bluetooth/transport.h"
#include "system/fault.h"

enum { ENCRYPTION_CHANGE = 8, KEY_REFRESH_COMPLETE = 48, READ_REMOTE_FEATURES = 4 };

enum { RESPONSE_TIMEOUT = 0x22 };

const char remote_feature_fields[] = "1Hc08";

static unsigned procedure_status(const struct LeReceive *packet, LeResult result)
{
    return result == LE_RESPONSE_TIMEOUT ? RESPONSE_TIMEOUT : le_peer_status(packet, result);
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
        hci_event(ENCRYPTION_CHANGE, literals.status_fields, procedure_status(packet, result),
                  link->handle, !!link->encrypted);
}

void le_refresh_complete(LeLink *link, const struct LeReceive *packet, LeResult result)
{
    hci_event(KEY_REFRESH_COMPLETE, literals.byte_handle_fields, procedure_status(packet, result),
              link->handle);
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
