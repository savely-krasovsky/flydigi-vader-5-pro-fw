#include "bluetooth/inquiry_event.h"
#include "bluetooth/bulk.h"
#include "bluetooth/handoff.h"

enum { RESULT_WITH_RSSI = 34, EXTENDED_RESULT = 47 };

static const char inquiry_fields[] = "1A11321";
static const char extended_inquiry_fields[] = "1A11321C048";

void inquiry_cancel(void)
{
    radio_stop_inquiry();
}

int inquiry_complete(InquiryResult *result)
{
    if (!result) {
        lmp_inquiry_complete();
    } else if (result->eir) {
        lmp_emit_event(EXTENDED_RESULT, extended_inquiry_fields, 1, result->remote.peer.address, 0,
                       0, result->remote.peer.device_class, result->remote.peer.clock_offset,
                       result->remote.rssi, result->eir);
        bt_free(result->eir);
        result->eir = NULL;
    } else {
        /* The original short form supplies an extra reserved byte. */
        lmp_emit_event(RESULT_WITH_RSSI, inquiry_fields, 1, result->remote.peer.address, 0, 0, 0,
                       result->remote.peer.device_class, result->remote.peer.clock_offset,
                       result->remote.rssi);
    }
    return 0;
}
