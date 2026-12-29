#include "sdk/btctrler/scan_start.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/classic_port.h"
#include "sdk/btctrler/discovery.h"
#include "sdk/btctrler/discovery_port.h"
#include "sdk/btctrler/handoff.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_idle.h"
#include "sdk/btctrler/slots.h"
#include "driver/br23.h"
#include "kernel/assert.h"
#include <string.h>

/* An inquiry scan ends this long before its turn does. */
enum { ALARM_LEAD_SLOTS = 8 };

enum { SCAN_WINDOW = FRAME_WINDOW_SCAN | 34 };

unsigned listen_for_page(RadioActivity *activity)
{
    (void)activity;
    RadioFrame *frame = page_scan->frame;
    if (!frame)
        return 0;
    unsigned tx = frame->tx_toggle & 1;
    BT_CONTROL &= ~CONTROL_PAGE_SCAN;
    BT_CONTROL |= CONTROL_PAGE_SCAN;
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
    radio_set_format(frame, scan->train, FRAME_PAGE_SCAN);
    frame->link_control[tx] = FRAME_ENABLE | PACKET_NULL;
    frame->tx_header[tx] = FRAME_HEADER_EMPTY;
    frame->tx_header[tx ^ 1] = FRAME_HEADER_EMPTY;
    radio_scan_gain(frame, &page_scan->agc);
    radio_frame_select(frame, SLOTS_EVEN);
    page_scan->substate = PAGE_SCAN_ID;
    page_scan->state = TURN_ACTIVE;
    discovery_alarm(TRAIN_ALARM_SLOTS);
    return 0;
}

static unsigned pause_page_scan(RadioActivity *activity)
{
    RadioFrame *frame = page_scan->frame;
    if (frame) {
        radio_frame_suspend(frame);
        BT_CONTROL |= CONTROL_UPDATE;
        discovery_cancel_alarm();
        if (page_scan->random)
            activity->slots = random_turn();
        BT_CONTROL |= CONTROL_REQUEST_SLEEP;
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
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(page_scan->fhs);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(page_scan->fhs);
    radio_rx_pointer(frame, 0, page_scan->fhs);
    radio_rx_pointer(frame, 1, page_scan->fhs);
    /* This controller listens on its own address only. */
    memcpy(page_scan->address[0], hci_info.address, sizeof hci_info.address);
    struct PageScan *scan = page_scan;
    radio_access_parity(scan->parity[0], hci_info.address);
    scan->substate = PAGE_SCAN_ID;
    scan->clock_offset = 0;
    scan->frame = frame;
    scan->random = 0;
    scan->count = 1;
    scan->index = 0;
    scan->state = TURN_PENDING;
    activity_init(&scan->activity, RADIO_PAGE_SCAN, DISCOVERY_SLOTS, 1, &page_scan_ops);
    baseband.state |= BASEBAND_PAGE_SCAN;
    activity_add(&scan->activity);
    radio_idle_enable();
}

static unsigned listen_for_inquiry(RadioActivity *activity)
{
    (void)activity;
    RadioFrame *frame = inquiry_scan->frame;
    radio_scan_gain(frame, &inquiry_scan->agc);
    radio_frame_select(frame, SLOTS_EVEN);
    inquiry_scan->substate = INQUIRY_SCAN_LISTENS;
    inquiry_scan->state = TURN_ACTIVE;
    discovery_alarm(inquiry_scan->activity.slots - ALARM_LEAD_SLOTS);
    return 0;
}

/* Keep the radio quiet after an inquiry response. The scheduler asks again after
 * a delay, so the guard can take several of them. The clock wraps meanwhile. */
static unsigned response_guard(uint32_t now)
{
    enum { GUARD_SLOTS = 32, MAX_DELAY_SLOTS = 8 };
    int delay = 0;
    uint32_t until = inquiry_scan->rx_clock + GUARD_SLOTS;
    if (until >= CLASSIC_CLOCK_WRAP) {
        if (now <= CLASSIC_CLOCK_WRAP / 2)
            until -= CLASSIC_CLOCK_WRAP;
        if (until > now)
            delay = (int)(until - now);
    } else if (until >= now && until - now < GUARD_SLOTS) {
        delay = (int)(until - now);
    }
    return delay < MAX_DELAY_SLOTS ? delay : MAX_DELAY_SLOTS;
}

static unsigned pause_inquiry_scan(RadioActivity *activity)
{
    (void)activity;
    struct InquiryScan *scan = inquiry_scan;
    if (scan->state == TURN_PAUSED)
        return 0;
    discovery_cancel_alarm();
    uint32_t now = classic_clock();
    radio_frame_suspend(scan->frame);
    BT_CONTROL |= CONTROL_UPDATE;
    inquiry_scan->state = TURN_PAUSED;
    return inquiry_scan->substate ? response_guard(now) : 0;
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
        enum { RESPONSE_TYPE_SHIFT = 16, RESPONSE_LENGTH_SHIFT = 20 };
        /* Capture the metadata before either exchange-base read. */
        uint8_t length = response->length;
        uint8_t type = response->packet_type;
        BR23_ASSERT(RADIO_DMA_OFFSET(inquiry_scan->eir) < UINT16_MAX);
        BT_INQUIRY_RESPONSE = RADIO_DMA_OFFSET(inquiry_scan->eir) |
                              (unsigned)type << RESPONSE_TYPE_SHIFT |
                              (unsigned)length << RESPONSE_LENGTH_SHIFT;
        frame->tx_header[0] = (length << FRAME_LENGTH_SHIFT) | ACL_CONTROL;
        frame->tx_header[1] = (length << FRAME_LENGTH_SHIFT) | ACL_CONTROL;
    }
    radio_fhs(hci_info.address, classic_device.device_class, 0, inquiry_scan->fhs);
    radio_tx_pointer(frame, 0, inquiry_scan->fhs);
    radio_tx_pointer(frame, 1, inquiry_scan->fhs);
    radio_set_format(frame, inquiry_scan->train, FRAME_INQUIRY_SCAN);
    unsigned control =
        FRAME_ENABLE | PACKET_FHS | response->enabled << FRAME_EXTENDED_RESPONSE_SHIFT;
    frame->link_control[0] = control;
    frame->link_control[1] = control | FRAME_CONTROL_BIT_4;
    inquiry_scan->substate = INQUIRY_SCAN_LISTENS;
    inquiry_scan->clock_offset = mode;
    inquiry_scan->frame = frame;
    inquiry_scan->state = TURN_PENDING;
    activity_init(&inquiry_scan->activity, RADIO_INQUIRY_SCAN, INQUIRY_SCAN_SLOTS, 1,
                  &inquiry_scan_ops);
    baseband.state |= BASEBAND_INQUIRY_SCAN;
    activity_add(&inquiry_scan->activity);
    radio_idle_enable();
}
