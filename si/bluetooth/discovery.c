#include "bluetooth/discovery.h"
#include "bluetooth/access_code.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "driver/br23.h"
#include "system/fault.h"
#include <string.h>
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

enum {
    DISCOVERY_ALARM = 1 << 9,
    ACTIVE = 2,
    SUSPENDED = 3,
    SCAN_WINDOW = 0x8022,
    FHS_TYPE = 2,
    PAGE_DURATION = 18,
};

void discovery_alarm(unsigned delay)
{
    BT_INTERRUPT_CLEAR |= DISCOVERY_ALARM;
    BT_DISCOVERY_CLOCK = classic_clock() + delay;
    BT_INTERRUPT_MASK |= DISCOVERY_ALARM;
}

void discovery_cancel_alarm(void)
{
    BT_INTERRUPT_CLEAR |= DISCOVERY_ALARM;
    BT_INTERRUPT_MASK &= ~DISCOVERY_ALARM;
}

static void setup_scan(RadioFrame *frame)
{
    frame->mode = 0;
    frame->window = SCAN_WINDOW;
    frame->bit_offset = 0;
    radio_set_offset(frame, 0);
}

static void prepare_fhs(RadioFrame *frame, uint8_t *packet)
{
    frame->lmp_rx_pointer[0] = (uintptr_t)packet - BT_EXCHANGE_BASE;
    frame->lmp_rx_pointer[1] = (uintptr_t)packet - BT_EXCHANGE_BASE;
    radio_rx_pointer(frame, 0, packet);
    radio_rx_pointer(frame, 1, packet);
}

static void scan_start(RadioFrame *frame, uint8_t *gain)
{
    radio_scan_gain(frame, gain);
    radio_frame_select(frame, 0);
}

static unsigned listen_for_page(RadioActivity *activity)
{
    (void)activity;
    RadioFrame *frame = page_scan->frame;
    if (!frame)
        return 0;
    unsigned tx = frame->tx_toggle & 1;
    BT_CONTROL &= ~(1u << 8);
    BT_CONTROL |= 1 << 8;
    memset(&page_scan->peer, 0, sizeof page_scan->peer);
    page_scan->private_data = 0;
    setup_scan(frame);
    if (++page_scan->index >= page_scan->count)
        page_scan->index = 0;
    radio_set_address(frame, page_scan->address[page_scan->index]);
    radio_set_parity(frame, page_scan->parity[page_scan->index]);
    radio_set_format(frame, page_scan->train, 5);
    frame->link_control[tx] = 0x4000;
    frame->tx_header[tx] = FHS_TYPE;
    frame->tx_header[tx ^ 1] = FHS_TYPE;
    scan_start(frame, &page_scan->agc);
    page_scan->substate = 0;
    page_scan->state = ACTIVE;
    discovery_alarm(PAGE_DURATION);
    return 0;
}

static unsigned pause_page_scan(RadioActivity *activity)
{
    RadioFrame *frame = page_scan->frame;
    if (frame) {
        radio_frame_suspend(frame);
        BT_CONTROL |= 1u << 31;
        discovery_cancel_alarm();
        if (page_scan->random)
            activity->slots = 32 + (RANDOM_NUMBER & 1) * 32;
        BT_CONTROL |= 1 << 10;
    }
    return 0;
}

static const ActivityOps page_scan_ops = {listen_for_page, pause_page_scan};

void radio_start_page_scan(void)
{
    if (page_scan)
        return;
    RadioFrame *frame = radio_frame_alloc();
    if (!frame)
        return;
    page_scan = bt_malloc(sizeof *page_scan);
    if (!page_scan) {
        radio_frame_release(frame);
        return;
    }
    prepare_fhs(frame, page_scan->fhs);
    memcpy(page_scan->address[0], hci_info.address, 6);
    radio_access_parity(page_scan->parity[0], hci_info.address);
    page_scan->substate = 0;
    page_scan->clock_offset = 0;
    page_scan->frame = frame;
    page_scan->random = 0;
    page_scan->count = 1;
    page_scan->index = 0;
    page_scan->state = 1;
    page_scan->activity.kind = RADIO_PAGE_SCAN;
    page_scan->activity.slots = 32;
    page_scan->activity.quota = 1;
    page_scan->activity.priority = 1;
    page_scan->activity.ops = &page_scan_ops;
    page_scan->activity.profile = 1;
    baseband.state |= PAGE_SCAN;
    activity_add(&page_scan->activity);
    radio_idle_enable();
}

static unsigned listen_for_inquiry(RadioActivity *activity)
{
    (void)activity;
    scan_start(inquiry_scan->frame, &inquiry_scan->agc);
    inquiry_scan->substate = 0;
    inquiry_scan->state = ACTIVE;
    discovery_alarm(inquiry_scan->activity.slots - 8);
    return 0;
}

static unsigned pause_inquiry_scan(RadioActivity *activity)
{
    (void)activity;
    if (inquiry_scan->state == SUSPENDED)
        return 0;
    discovery_cancel_alarm();
    uint32_t now = classic_clock();
    radio_frame_suspend(inquiry_scan->frame);
    BT_CONTROL |= 1u << 31;
    inquiry_scan->state = SUSPENDED;
    if (!inquiry_scan->substate)
        return 0;
    /* Keep the radio quiet after an inquiry response. The delay can be
     * split over several scheduler turns at the native clock boundary. */
    enum { WRAP = 1 << 27, GUARD = 32 };
    uint32_t until = inquiry_scan->rx_clock + GUARD;
    if (until < now)
        return 0;
    if (until < WRAP) {
        if (until - now >= GUARD)
            return 0;
    } else if (now <= WRAP / 2) {
        until -= WRAP;
        if (until <= now)
            return 0;
    }
    return until - now >= 8 ? 8 : until - now;
}

static const ActivityOps inquiry_scan_ops = {listen_for_inquiry, pause_inquiry_scan};
const uint8_t general_inquiry_address[6] = {0x33, 0x8b, 0x9e};
const uint8_t general_inquiry_parity[5] = {0xe2, 0x3a, 0x1a, 0x33, 0x02};

void radio_start_inquiry_scan(unsigned mode)
{
    if (inquiry_scan)
        return;
    RadioFrame *frame = radio_frame_alloc();
    if (!frame)
        return;
    inquiry_scan = bt_malloc(sizeof *inquiry_scan);
    if (!inquiry_scan) {
        radio_frame_release(frame);
        return;
    }
    setup_scan(frame);
    radio_set_address(frame, general_inquiry_address);
    radio_set_parity(frame, general_inquiry_parity);
    InquiryResponse *response = &classic_device.response;
    memcpy(inquiry_scan->eir, response->data, response->length);
    if (response->enabled) {
        if ((uintptr_t)inquiry_scan->eir - BT_EXCHANGE_BASE >= 0xffff) {
            cpu_assert_debug();
            for (;;) {
            }
        }
        BT_INQUIRY_RESPONSE = ((uintptr_t)inquiry_scan->eir - BT_EXCHANGE_BASE) |
                              (unsigned)response->packet_type << 16 |
                              (unsigned)response->length << 20;
        frame->tx_header[0] = frame->tx_header[1] = (response->length << 3) | 3;
    }
    radio_fhs(hci_info.address, classic_device.device_class, 0, inquiry_scan->fhs);
    radio_tx_pointer(frame, 0, inquiry_scan->fhs);
    radio_tx_pointer(frame, 1, inquiry_scan->fhs);
    radio_set_format(frame, inquiry_scan->train, 11);
    frame->link_control[0] = 0x4002 | response->enabled << 8;
    frame->link_control[1] = 0x4012 | response->enabled << 8;
    inquiry_scan->substate = 0;
    inquiry_scan->clock_offset = mode;
    inquiry_scan->frame = frame;
    inquiry_scan->state = 1;
    inquiry_scan->activity.kind = RADIO_INQUIRY_SCAN;
    inquiry_scan->activity.slots = 26;
    inquiry_scan->activity.quota = 1;
    inquiry_scan->activity.priority = 1;
    inquiry_scan->activity.ops = &inquiry_scan_ops;
    inquiry_scan->activity.profile = 1;
    baseband.state |= INQUIRY_SCAN;
    activity_add(&inquiry_scan->activity);
    radio_idle_enable();
}
