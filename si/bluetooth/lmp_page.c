#include "bluetooth/lmp_scan.h"
#include "reconstruction/catalog.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/discovery.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/lmp.h"
#include "bluetooth/scan_retry.h"
#include "bluetooth/transport.h"
#include "system/task_timer.h"

enum {
    HCI_PAGE_TIMEOUT = 4,
    HCI_PAGE_CANCELLED = 0xfd,
    CONNECTION_COMPLETE = 3,
    REMOTE_NAME_COMPLETE = 7,
};

PageRequest page_request;

void begin_page(void *argument)
{
    (void)argument;
    if (lmp_detach_idle()) {
        page_request.timer = 0;
        radio_start_page(page_request.repetition, page_request.clock_offset);
    } else {
        page_request.timer = timer_once(&page_request, begin_page, RETRY_MS);
    }
}

const char page_complete_fields[] = "1HA11";
_Static_assert(sizeof page_complete_fields == sizeof catalog.page_complete_fields,
               "Classic connection completion format");

void lmp_page_complete(const uint8_t *address, int reason)
{
    if (page_request.name_request) {
        if (reason == PAGE_EXPIRED) {
            radio_cancel_page();
            page_request.name_request = 0;
            lmp_emit_event(REMOTE_NAME_COMPLETE, catalog.literals.local_address_fields,
                           HCI_PAGE_TIMEOUT, address);
        }
    } else if (reason == PAGE_EXPIRED) {
        radio_cancel_page();
        lmp_emit_event(CONNECTION_COMPLETE, catalog.page_complete_fields, HCI_PAGE_TIMEOUT, 0,
                       address, 1, 0);
    } else if (reason == PAGE_ABORTED) {
        lmp_emit_event(CONNECTION_COMPLETE, catalog.page_complete_fields, HCI_PAGE_CANCELLED, 0,
                       address, 1, 0);
    }
    lmp_scan_enable(hci_info.scan_enable);
}

uint8_t lmp_name_pending(void)
{
    return page_request.name_request;
}
