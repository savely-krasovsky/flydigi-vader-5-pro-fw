#include "bluetooth/le_disconnect.h"
#include "reconstruction/literals.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/transport.h"

enum { DISCONNECTION_COMPLETE = 5, FAILED_TO_ESTABLISH = 0x3e };

void le_disconnect_complete(unsigned handle, uint8_t reason)
{
    hci_event(DISCONNECTION_COMPLETE, literals.status_fields, 0, handle, reason);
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
