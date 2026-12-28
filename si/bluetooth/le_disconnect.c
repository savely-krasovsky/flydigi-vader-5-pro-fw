#include "bluetooth/le_disconnect.h"
#include "bluetooth/hci_codes.h"
#include "bluetooth/hci_command.h"
#include "bluetooth/le_config.h"
#include "bluetooth/transport.h"

void le_disconnect_complete(unsigned handle, uint8_t reason)
{
    hci_event(HCI_EVENT_DISCONNECTION_COMPLETE, "1H1", 0, handle, reason);
}

void le_disconnected(LeLink *link, uint8_t reason)
{
    if (link->state == LE_TERMINATED)
        return;
    uint8_t handle = link->handle;
    link->state = LE_TERMINATED;
    worker_wake(&le_layer.worker);
    le_disconnect_complete(handle, reason);
}

void le_connection_failed(LeLink *link)
{
    le_disconnected(link, HCI_FAILED_TO_ESTABLISH);
}
