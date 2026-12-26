#include "bluetooth/lmp_scan.h"
#include "bluetooth/lmp_name.h"
#include "bluetooth/commands.h"
#include "bluetooth/inquiry.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/discovery.h"
#include "bluetooth/dispatch.h"
#include "bluetooth/lmp.h"
#include "bluetooth/scan_retry.h"
#include "bluetooth/transport.h"
#include "system/interrupt.h"
#include "system/task_timer.h"
#include <string.h>

enum {
    INQUIRY_SCAN = 1,
    PAGE_SCAN = 2,
    PAGE_TIMEOUT = 4,
    CONNECTION_COMPLETE = 3,
    REMOTE_NAME_COMPLETE = 7,
};

PageRequest page_request;

void lmp_cancel_page_scan(void)
{
    if (pending_page_scan.timer) {
        timer_cancel(pending_page_scan.timer);
        pending_page_scan.timer = 0;
    }
    radio_stop_page_scan();
}

void lmp_cancel_inquiry_scan(void)
{
    if (pending_inquiry_scan.timer) {
        timer_cancel(pending_inquiry_scan.timer);
        pending_inquiry_scan.timer = 0;
    }
    radio_stop_inquiry_scan();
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
            timer_cancel(pending_inquiry_scan.timer);
        pending_inquiry_scan.mode = 0;
        pending_inquiry_scan.timer = timer_once(&pending_inquiry_scan, begin_inquiry_scan, 10);
    }
    if (mode & PAGE_SCAN) {
        if (pending_page_scan.timer)
            timer_cancel(pending_page_scan.timer);
        pending_page_scan.mode = 0;
        pending_page_scan.timer = timer_once(&pending_page_scan, begin_page_scan, 300);
    }
}

static void begin_page(void *argument)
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
        if (reason == -35) {
            radio_stop_page(true);
            page_request.name_request = 0;
            lmp_emit_event(REMOTE_NAME_COMPLETE, local_address_fields, PAGE_TIMEOUT, address);
        }
    } else if (reason == -35 || reason == -22) {
        if (reason == -35)
            radio_stop_page(true);
        lmp_emit_event(CONNECTION_COMPLETE, page_complete_fields,
                       reason == -35 ? PAGE_TIMEOUT : 0xfd, 0, address, 1, 0);
    }
    lmp_scan_enable(hci_info.scan_enable);
}

uint8_t lmp_name_pending(void)
{
    return page_request.name_request;
}

void lmp_cancel_page(void)
{
    if (page_request.timer) {
        timer_cancel(page_request.timer);
        page_request.timer = 0;
        lmp_page_complete(page_request.address, -22);
    }
    page_request.name_request = 0;
    radio_stop_page(true);
}

void lmp_page(bool name_request, const uint8_t *address, uint8_t repetition, uint32_t offset)
{
    if (page_request.timer)
        lmp_cancel_page();
    interrupt_lock();
    memcpy(page_request.address, address, sizeof page_request.address);
    page_request.name_request = name_request;
    page_request.repetition = repetition;
    page_request.clock_offset = offset;
    interrupt_unlock();
    page_request.timer = timer_once(&page_request, begin_page, 20);
}

void lmp_inquiry_complete(void)
{
    enum { INQUIRY_COMPLETE = 1 };
    inquiry_cancel();
    lmp_emit_event(INQUIRY_COMPLETE, opcode_only, 0);
}

void lmp_remote_name(const uint8_t *address, uint8_t repetition)
{
    LmpConnection *connection = lmp_by_address(address);
    if (connection)
        lmp_request_name(connection);
    else
        lmp_page(true, address, repetition, 0);
}
