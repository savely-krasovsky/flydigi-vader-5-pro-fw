#include "sdk/btctrler/lmp_scan.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/discovery.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/scan_retry.h"
#include "sdk/btctrler/scan_stop.h"
#include "sdk/btctrler/transport.h"
#include "kernel/task_timer.h"

/* HCI Write Scan Enable */
enum { INQUIRY_SCAN = 1, PAGE_SCAN = 2 };

enum { INQUIRY_SCAN_DELAY_MS = 10, PAGE_SCAN_DELAY_MS = 300 };

void lmp_cancel_inquiry_scan(void)
{
    if (pending_inquiry_scan.timer) {
        timer_cancel_once(pending_inquiry_scan.timer);
        pending_inquiry_scan.timer = 0;
    }
    radio_cancel_inquiry_scan();
}

void lmp_cancel_page_scan(void)
{
    if (pending_page_scan.timer) {
        timer_cancel_once(pending_page_scan.timer);
        pending_page_scan.timer = 0;
    }
    radio_cancel_page_scan();
}

void lmp_scan_enable(uint8_t mode)
{
    hci_info.scan_enable = mode;
    if (!(mode & INQUIRY_SCAN))
        lmp_cancel_inquiry_scan();
    if (!(mode & PAGE_SCAN))
        lmp_cancel_page_scan();
    if (mode & INQUIRY_SCAN) {
        if (pending_inquiry_scan.timer)
            timer_cancel_once(pending_inquiry_scan.timer);
        pending_inquiry_scan.mode = 0;
        pending_inquiry_scan.timer =
            timer_once(&pending_inquiry_scan, begin_inquiry_scan, INQUIRY_SCAN_DELAY_MS);
    }
    if (mode & PAGE_SCAN) {
        if (pending_page_scan.timer)
            timer_cancel_once(pending_page_scan.timer);
        pending_page_scan.mode = 0;
        pending_page_scan.timer =
            timer_once(&pending_page_scan, begin_page_scan, PAGE_SCAN_DELAY_MS);
    }
}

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

void lmp_page_complete(const uint8_t *address, int reason)
{
    if (page_request.name_request) {
        if (reason == PAGE_EXPIRED) {
            radio_cancel_page();
            page_request.name_request = 0;
            lmp_emit_event(HCI_EVENT_REMOTE_NAME, "1A", HCI_PAGE_TIMEOUT, address);
        }
    } else if (reason == PAGE_EXPIRED) {
        radio_cancel_page();
        lmp_emit_event(HCI_EVENT_CONNECTION_COMPLETE, page_complete_fields, HCI_PAGE_TIMEOUT, 0,
                       address, LINK_TYPE_ACL, 0);
    } else if (reason == PAGE_ABORTED) {
        lmp_emit_event(HCI_EVENT_CONNECTION_COMPLETE, page_complete_fields, HCI_PAGE_CANCELLED, 0,
                       address, LINK_TYPE_ACL, 0);
    }
    lmp_scan_enable(hci_info.scan_enable);
}

uint8_t lmp_name_pending(void)
{
    return page_request.name_request;
}
