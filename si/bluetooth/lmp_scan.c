#include "bluetooth/lmp_scan.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/discovery.h"
#include "bluetooth/scan_retry.h"
#include "system/task_timer.h"

enum { INQUIRY_SCAN = 1, PAGE_SCAN = 2 };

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
        pending_inquiry_scan.timer = timer_once(&pending_inquiry_scan, begin_inquiry_scan, 10);
    }
    if (mode & PAGE_SCAN) {
        if (pending_page_scan.timer)
            timer_cancel_once(pending_page_scan.timer);
        pending_page_scan.mode = 0;
        pending_page_scan.timer = timer_once(&pending_page_scan, begin_page_scan, 300);
    }
}
