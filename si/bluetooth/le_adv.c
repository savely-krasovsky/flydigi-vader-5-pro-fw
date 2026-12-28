#include "bluetooth/le_adv.h"
#include "bluetooth/le_peripheral.h"
#include "bluetooth/le_event.h"

enum { ADV_TIMEOUT = 0x3c };

#pragma data_seg(".ble_ll_data")
Advertising *advertising = NULL;
const LeCallbacks advertiser_callbacks = {.received = le_adv_received};

void le_directed_timeout(void *context)
{
    if (context) {
        le_adv_disable();
        le_connection_complete(NULL, ADV_TIMEOUT);
    }
}
