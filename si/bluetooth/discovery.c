#include "bluetooth/discovery.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_idle.h"

enum { PAGING = 1, PAGE_SCAN = 4, INQUIRY_SCAN = 8, ROLE_SWITCH = 32 };

void radio_release_address(uint8_t address)
{
    baseband.addresses &= ~(1u << address);
}

void radio_stop_inquiry_scan(void)
{
    if (!inquiry_scan)
        return;
    activity_remove(&inquiry_scan->activity);
    radio_idle_enable();
    baseband.state &= ~INQUIRY_SCAN;
    radio_frame_release(inquiry_scan->frame);
    bt_free(inquiry_scan);
    inquiry_scan = NULL;
}

void radio_stop_page_scan(void)
{
    if (!page_scan)
        return;
    activity_remove(&page_scan->activity);
    radio_idle_enable();
    baseband.state &= ~(PAGE_SCAN | ROLE_SWITCH);
    if (page_scan->frame)
        radio_frame_release(page_scan->frame);
    bt_free(page_scan);
    page_scan = NULL;
}

void radio_stop_page(bool release_address)
{
    if (!page)
        return;
    if (release_address)
        radio_release_address(page->lt_address);
    activity_remove(&page->activity);
    radio_idle_enable();
    baseband.state &= ~(PAGING | ROLE_SWITCH);
    if (page->frame)
        radio_frame_release(page->frame);
    if (page->complete)
        page->complete(page->peer.address, -22);
    bt_free(page);
    page = NULL;
}
