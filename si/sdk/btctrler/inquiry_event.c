#include "sdk/btctrler/inquiry_event.h"
#include "sdk/btctrler/bulk.h"
#include "sdk/btctrler/handoff.h"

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
        lmp_emit_event(HCI_EVENT_EXTENDED_INQUIRY_RESULT, extended_inquiry_fields, 1,
                       result->remote.peer.address, 0, 0, result->remote.peer.device_class,
                       result->remote.peer.clock_offset, result->remote.rssi, result->eir);
        bt_free(result->eir);
        result->eir = NULL;
    } else {
        /* The factory passes one zero too many here. The fields after it shift, and
         * the low byte of the clock offset goes out as the RSSI. */
        lmp_emit_event(HCI_EVENT_INQUIRY_RESULT_RSSI, inquiry_fields, 1,
                       result->remote.peer.address, 0, 0, 0, result->remote.peer.device_class,
                       result->remote.peer.clock_offset, result->remote.rssi);
    }
    return 0;
}
