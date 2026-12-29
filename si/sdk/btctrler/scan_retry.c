#include "sdk/btctrler/scan_retry.h"
#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/scan_start.h"
#include "kernel/task_timer.h"

ScanRequest pending_page_scan, pending_inquiry_scan;

bool lmp_detach_idle(void)
{
    for (LmpConnection *c = connections; c < connections + BR_EDR_LINKS; ++c)
        if (c->state & DETACH_SENT || (c->handle && c->detaching))
            return false;
    return true;
}

void begin_page_scan(void *argument)
{
    (void)argument;
    if (lmp_detach_idle()) {
        pending_page_scan.timer = 0;
        radio_start_page_scan();
    } else {
        pending_page_scan.timer = timer_once(&pending_page_scan, begin_page_scan, RETRY_MS);
    }
}

void begin_inquiry_scan(void *argument)
{
    (void)argument;
    if (lmp_detach_idle()) {
        pending_inquiry_scan.timer = 0;
        radio_start_inquiry_scan(pending_inquiry_scan.mode);
    } else {
        pending_inquiry_scan.timer =
            timer_once(&pending_inquiry_scan, begin_inquiry_scan, RETRY_MS);
    }
}
