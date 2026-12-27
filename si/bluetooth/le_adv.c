#include "bluetooth/le_adv.h"
#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_event.h"

enum { ADV_TIMEOUT = 0x3c };

Advertising *advertising;
const LeCallbacks advertiser_callbacks = {.received = le_adv_received};

LeSlot *le_advertising_slot(void)
{
    return advertising && advertising->sender ? advertising->sender->slot : NULL;
}

void le_directed_timeout(void *context)
{
    if (context) {
        le_adv_disable();
        le_connection_complete(NULL, ADV_TIMEOUT);
    }
}
