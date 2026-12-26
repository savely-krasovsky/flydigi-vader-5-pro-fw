#include "bluetooth/discovery.h"
#include "bluetooth/access_code.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_sleep.h"
#include "driver/br23.h"
#include "system/fault.h"
#include <string.h>

void radio_release_address(uint8_t address)
{
    baseband.addresses &= ~(1u << address);
}

/* The BR23 Classic RF page_disable and link_page_disable share a
 * section. The public cancellation entry always returns the address. */
#define PAGE_CODE __attribute__((section(".text.classic_rf_code.page")))

PAGE_CODE void radio_stop_page(bool release_address)
{
    if (!page)
        return;
    if (release_address)
        radio_release_address(page->lt_address);
    activity_remove(&page->activity);
    radio_idle_enable();
    baseband.state &= ~(BASEBAND_PAGING | BASEBAND_ROLE_SWITCH);
    if (page->frame)
        radio_frame_release(page->frame);
    if (page->complete)
        page->complete(page->remote.peer.address, PAGE_ABORTED);
    bt_free(page);
    page = NULL;
}

PAGE_CODE void radio_cancel_page(void)
{
    radio_stop_page(true);
}

enum {
    ACTIVE = 2,
    SUSPENDED = 3,
    SCAN_WINDOW = 0x8022,
    FHS_TYPE = 2,
    PAGE_DURATION = 18,
};

/* The BR23 controller keeps link_agc_reset and page_scan_resume
 * in classic_rf_code. The page callback calls the gain step directly. */
#define DISCOVERY_CODE __attribute__((section(".text.classic_rf_code.discovery")))

static const int8_t scan_gains[] = {8, 8, 21, 21, 27, 27};

DISCOVERY_CODE void radio_scan_gain(RadioFrame *frame, uint8_t *index)
{
    uint8_t next = *index + 1;
    if (next >= sizeof scan_gains)
        next = 0;
    *index = next;
    radio_gain(frame, false, scan_gains[next]);
}

DISCOVERY_CODE unsigned listen_for_page(RadioActivity *activity)
{
    (void)activity;
    RadioFrame *frame = page_scan->frame;
    if (!frame)
        return 0;
    unsigned tx = frame->tx_toggle & 1;
    BT_CONTROL &= ~(1u << 8);
    BT_CONTROL |= 1 << 8;
    memset(&page_scan->remote, 0, sizeof page_scan->remote);
    frame->mode = 0;
    frame->window = SCAN_WINDOW;
    frame->bit_offset = 0;
    radio_set_offset(frame, 0);
    struct PageScan *scan = page_scan;
    if (++scan->index >= scan->count)
        scan->index = 0;
    radio_set_address(frame, scan->address[scan->index]);
    radio_set_parity(frame, scan->parity[scan->index]);
    radio_set_format(frame, scan->train, 5);
    frame->link_control[tx] = 0x4000;
    frame->tx_header[tx] = FHS_TYPE;
    frame->tx_header[tx ^ 1] = FHS_TYPE;
    radio_scan_gain(frame, &page_scan->agc);
    radio_frame_select(frame, 0);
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

static void start_page_scan(const uint8_t (*addresses)[6], unsigned count, uint8_t random)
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
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(page_scan->fhs);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(page_scan->fhs);
    radio_rx_pointer(frame, 0, page_scan->fhs);
    radio_rx_pointer(frame, 1, page_scan->fhs);
    memcpy(page_scan->address, addresses, sizeof *addresses * count);
    struct PageScan *scan = page_scan;
    unsigned used = 0;
    while (count) {
        radio_access_parity(scan->parity[used], addresses[used]);
        --count;
        ++used;
    }
    scan->substate = 0;
    scan->clock_offset = 0;
    scan->frame = frame;
    scan->random = random;
    scan->count = used;
    scan->index = 0;
    scan->state = 1;
    scan->activity.kind = RADIO_PAGE_SCAN;
    scan->activity.slots = 32;
    scan->activity.quota = 1;
    scan->activity.priority = 1;
    scan->activity.ops = &page_scan_ops;
    scan->activity.profile = 1;
    baseband.state |= BASEBAND_PAGE_SCAN;
    activity_add(&scan->activity);
    radio_idle_enable();
}

void radio_start_page_scan(void)
{
    /* This controller listens on its own address only. */
    start_page_scan(&hci_info.address, 1, 0);
}

static unsigned listen_for_inquiry(RadioActivity *activity)
{
    (void)activity;
    RadioFrame *frame = inquiry_scan->frame;
    radio_scan_gain(frame, &inquiry_scan->agc);
    radio_frame_select(frame, 0);
    inquiry_scan->substate = 0;
    inquiry_scan->state = ACTIVE;
    discovery_alarm(inquiry_scan->activity.slots - 8);
    return 0;
}

static unsigned pause_inquiry_scan(RadioActivity *activity)
{
    (void)activity;
    struct InquiryScan *scan = inquiry_scan;
    if (scan->state == SUSPENDED)
        return 0;
    discovery_cancel_alarm();
    uint32_t now = classic_clock();
    radio_frame_suspend(scan->frame);
    BT_CONTROL |= 1u << 31;
    inquiry_scan->state = SUSPENDED;
    /* Keep the radio quiet after an inquiry response. The delay can be
     * split over several scheduler turns at the native clock boundary. */
    enum { GUARD = 32 };
    int delay = 0;
    if (inquiry_scan->substate) {
        uint32_t until = inquiry_scan->rx_clock + GUARD;
        if (until >= now) {
            if (until >= CLASSIC_CLOCK_WRAP) {
                if (now > CLASSIC_CLOCK_WRAP / 2) {
                    delay = until - now;
                } else {
                    until -= CLASSIC_CLOCK_WRAP;
                    if (until > now)
                        delay = until - now;
                }
            } else if (until - now < GUARD) {
                delay = until - now;
            }
        }
    }
    return delay < 8 ? delay : 8;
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
    frame->mode = 0;
    frame->window = SCAN_WINDOW;
    frame->bit_offset = 0;
    radio_set_offset(frame, 0);
    radio_set_address(frame, general_inquiry_address);
    radio_set_parity(frame, general_inquiry_parity);
    InquiryResponse *response = &classic_device.response;
    memcpy(inquiry_scan->eir, response->data, response->length);
    if (response->enabled) {
        /* Capture the metadata before either exchange-base read. */
        uint8_t length = response->length;
        uint8_t type = response->packet_type;
        if (RADIO_DMA_OFFSET(inquiry_scan->eir) >= 0xffff) {
            cpu_assert_debug();
            for (;;) {
            }
        }
        BT_INQUIRY_RESPONSE =
            RADIO_DMA_OFFSET(inquiry_scan->eir) | (unsigned)type << 16 | (unsigned)length << 20;
        frame->tx_header[0] = (length << 3) | 3;
        frame->tx_header[1] = (length << 3) | 3;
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
    baseband.state |= BASEBAND_INQUIRY_SCAN;
    activity_add(&inquiry_scan->activity);
    radio_idle_enable();
}

static unsigned send_page(RadioActivity *activity)
{
    (void)activity;
    struct Page *request = page;
    RadioFrame *frame = request->frame;
    if (!frame)
        return 0;
    unsigned tx = frame->tx_toggle & 1;
    request->substate = 0;
    request->clock_offset = classic_device.clock_base;
    radio_set_offset(frame, request->remote.peer.clock_offset);
    radio_set_address(frame, request->remote.peer.address);
    radio_set_parity(frame, request->remote.peer.parity);
    frame->mode = 0;
    frame->window = 80;
    /* The transmit bank keeps the original FHS buffer. The train and
     * gain settings belong to the page active after the DMA update. */
    radio_tx_pointer(frame, tx, request->fhs);
    radio_set_format(frame, page->train, 4);
    frame->link_control[tx] = 0x4002;
    frame->link_control[tx ^ 1] = 0x4001;
    radio_tx_clear(frame, tx);
    radio_tx_clear(frame, tx ^ 1);
    frame->tx_header[tx] = FHS_TYPE;
    frame->tx_header[tx ^ 1] = FHS_TYPE;
    radio_scan_gain(frame, &page->agc);
    radio_frame_select(frame, 0);
    page->state = ACTIVE;
    discovery_alarm(PAGE_DURATION);
    return 0;
}

static unsigned pause_page(RadioActivity *activity)
{
    RadioFrame *frame = page->frame;
    if (frame) {
        page->state = SUSPENDED;
        radio_frame_suspend(frame);
        BT_CONTROL |= 1u << 31;
        discovery_cancel_alarm();
        if (page->random)
            activity->slots = 32 + (RANDOM_NUMBER & 1) * 32;
    }
    return 0;
}

static const ActivityOps page_ops = {send_page, pause_page};
static const uint16_t train_repetitions[] = {1, 128, 256};

static void start_page(uint8_t repetition, uint32_t peer_offset, uint16_t timeout)
{
    if (page)
        return;
    int active = 0;
    for (ListHead *entry = baseband.links.next; entry != &baseband.links; entry = entry->next) {
        RadioLink *link = (RadioLink *)entry;
        if (link->frame)
            ++active;
    }
    if (active >= BR_EDR_LINKS)
        return;

    RadioFrame *frame = radio_frame_alloc();
    if (!frame)
        return;
    page = bt_malloc(sizeof *page);
    if (!page) {
        radio_frame_release(frame);
        return;
    }
    radio_frame_power(frame, radio_config.maximum.page);
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(page->fhs);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(page->fhs);
    radio_rx_pointer(frame, 0, page->fhs);
    radio_rx_pointer(frame, 1, page->fhs);
    memcpy(page->remote.peer.address, page_request.address, 6);
    memcpy(page->address, hci_info.address, 6);
    struct Page *request = page;
    radio_access_parity(request->remote.peer.parity, page_request.address);
    radio_access_parity(request->parity, hci_info.address);

    request->substate = 0;
    request->train_clock = classic_clock();
    request->lt_address = radio_allocate_address();
    /* The repetition counter wraps after 256 trains in mode R2. */
    request->train_limit = train_repetitions[repetition];
    request->clock_offset = classic_device.clock_base;
    request->remote.repetition = repetition;
    request->remote.peer.clock_offset = peer_offset;
    request->frame = frame;
    request->random = 0;
    request->complete = lmp_page_complete;
    request->timeout = classic_clock_add(classic_clock(), timeout * 1000 / BT_SLOT_US);
    request->state = 1;
    radio_fhs(request->address, classic_device.device_class, request->lt_address, request->fhs);
    baseband.state |= BASEBAND_PAGING;
    request->activity.kind = RADIO_PAGE;
    request->activity.slots = 32;
    request->activity.quota = 1;
    request->activity.priority = 1;
    request->activity.ops = &page_ops;
    request->activity.profile = 1;
    radio_idle_disable();
    activity_add(&page->activity);
}

void radio_start_page(uint8_t repetition, uint32_t offset)
{
    /* The host's valid bit is outside the 15-bit slot offset. Take
     * the timeout with the request, before allocating radio resources. */
    uint16_t peer_offset = offset & 0x8000 ? (uint16_t)(offset << 1) : 0;
    uint16_t timeout = classic_device.page_timeout;
    start_page(repetition, peer_offset, timeout);
}
