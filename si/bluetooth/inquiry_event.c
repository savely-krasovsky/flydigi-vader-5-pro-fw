#include "bluetooth/inquiry_event.h"
#include "bluetooth/bulk.h"

enum { RESULT_WITH_RSSI = 34, EXTENDED_RESULT = 47 };

const char inquiry_fields[] = "1A11321";
const char extended_inquiry_fields[] = "1A11321C048";

_Static_assert(sizeof inquiry_fields == sizeof catalog.inquiry_fields &&
                   sizeof extended_inquiry_fields == sizeof catalog.extended_inquiry_fields,
               "Inquiry event format lengths");

void inquiry_cancel(void)
{
    radio_stop_inquiry();
}

int inquiry_complete(InquiryResult *result)
{
    if (!result) {
        lmp_inquiry_complete();
    } else if (result->eir) {
        lmp_emit_event(EXTENDED_RESULT, catalog.extended_inquiry_fields, 1,
                       result->remote.peer.address, 0, 0, result->remote.peer.device_class,
                       result->remote.peer.clock_offset, result->remote.rssi, result->eir);
        bt_free(result->eir);
        result->eir = NULL;
    } else {
        /* The original short form supplies an extra reserved byte. */
        lmp_emit_event(RESULT_WITH_RSSI, catalog.inquiry_fields, 1, result->remote.peer.address, 0,
                       0, 0, result->remote.peer.device_class, result->remote.peer.clock_offset,
                       result->remote.rssi);
    }
    return 0;
}
