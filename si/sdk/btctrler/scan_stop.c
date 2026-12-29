#include "sdk/btctrler/scan_stop.h"
#include "sdk/btctrler/discovery.h"
#include "sdk/btctrler/radio_idle.h"
#include "sdk/btctrler/slots.h"

void radio_stop_inquiry_scan(void)
{
    if (!inquiry_scan)
        return;
    activity_remove(&inquiry_scan->activity);
    radio_idle_enable();
    baseband.state &= ~BASEBAND_INQUIRY_SCAN;
    radio_frame_release(inquiry_scan->frame);
    bt_free(inquiry_scan);
    inquiry_scan = NULL;
}

void radio_cancel_inquiry_scan(void)
{
    radio_stop_inquiry_scan();
}

void radio_stop_page_scan(void)
{
    if (!page_scan)
        return;
    activity_remove(&page_scan->activity);
    radio_idle_enable();
    baseband.state &= ~(BASEBAND_PAGE_SCAN | BASEBAND_ROLE_SWITCH);
    if (page_scan->frame)
        radio_frame_release(page_scan->frame);
    bt_free(page_scan);
    page_scan = NULL;
}

void radio_cancel_page_scan(void)
{
    radio_stop_page_scan();
}
