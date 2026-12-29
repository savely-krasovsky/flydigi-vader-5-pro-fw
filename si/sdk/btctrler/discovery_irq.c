#include "sdk/btctrler/discovery_irq.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/discovery_port.h"
#include "sdk/btctrler/discovery_rx.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/handoff.h"
#include "sdk/btctrler/inquiry.h"
#include "sdk/btctrler/inquiry_rx.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_link.h"
#include "sdk/btctrler/radio_switch.h"
#include "sdk/btctrler/random_page.h"
#include "sdk/btctrler/scan_start.h"
#include "sdk/btctrler/slots.h"
#include "driver/br23.h"

/* When the alarm rings if nothing is received. */
enum {
    PAGE_REPLY_SLOTS = 16,
    PAGE_ACK_SLOTS = 32,
    SCAN_REPLY_SLOTS = 16,
    SCAN_POLL_SLOTS = 2,
    SCAN_RETRY_SLOTS = 20,
};

/* The first packet of the pager can come anywhere in this window. */
enum { SCAN_REPLY_WINDOW_US = 440 };

/* How long a page repeats one train: 1.28 s. */
enum { PAGE_TRAIN_SLOTS = 2048 };

static void answer_scan(RadioFrame *frame, const FhsInfo *peer, unsigned bank, uint8_t procedure)
{
    /* The alarm can promote another scan. Advance the current request,
     * but reply to the peer selected with the receive descriptor. */
    struct PageScan *scan = page_scan;
    ++scan->substate;
    frame->mode = peer->lt_address;
    radio_set_format(frame, scan->train, procedure);
    frame->link_control[bank] = FRAME_ENABLE | FRAME_CONTROL_BIT_4 | PACKET_NULL;
    frame->link_control[bank ^ 1] = FRAME_ENABLE | PACKET_NULL;
    frame->tx_header[bank] = FRAME_HEADER_EMPTY;
    scan = page_scan;
    if (scan->substate >= PAGE_SCAN_DONE) {
        discovery_cancel_alarm();
        scan->state = TURN_DONE;
        discovery_enable_link(frame, false);
        scan->frame = NULL;
        radio_open_link(frame, peer, LINK_ROLE_SLAVE, scan->bit_offset);
    }
}

static bool receive_fhs(RadioFrame *frame, struct PageScan *scan, FhsInfo *remote, unsigned status)
{
    if (frame_packet_type(status) != PACKET_FHS)
        return false;
    RadioPeer *peer = &remote->peer;
    uint32_t clock = discovery_read_fhs(remote, scan->fhs)->peer.clock;
    peer->clock_offset = clock - radio_rx_clock(frame);
    frame->window = BT_RX_WINDOW;
    scan->rx_bit = discovery_sync_bit(frame);
    if (scan->rx_bit < SEARCH_EDGE_US)
        peer->clock_offset++;
    radio_set_offset(frame, (int32_t)peer->clock_offset);
    radio_set_address(frame, peer->address);
    radio_set_parity(frame, peer->parity);
    discovery_alarm(SCAN_POLL_SLOTS);
    return true;
}

static void scan_received(RadioFrame *frame, FhsInfo *peer)
{
    unsigned rx = (~frame->rx_toggle) & 1;
    unsigned bank = frame->tx_toggle & 1;
    unsigned status = frame->rx_status[rx];
    if (frame_flags(status) != FRAME_RX_GOOD)
        return;
    radio_gain(frame, true, 0);
    struct PageScan *scan = page_scan;
    uint8_t procedure = FRAME_SLAVE;
    switch (scan->substate) {
        case PAGE_SCAN_ID:
            radio_frame_phase(frame, SLOTS_ALL);
            frame->window = SCAN_REPLY_WINDOW_US;
            discovery_sync_bit(frame);
            discovery_alarm(SCAN_REPLY_SLOTS);
            procedure = FRAME_PAGE_SCAN_REPLY;
            break;
        case PAGE_SCAN_FHS:
            if (!receive_fhs(frame, scan, peer, status))
                return;
            break;
        case PAGE_SCAN_POLL:
            discovery_accept_page();
            break;
        case PAGE_SCAN_DONE:
            frame->rx_toggle = 0;
            break;
        default:
            return;
    }
    answer_scan(frame, peer, bank, procedure);
}

/* Callers check the callback before entering the completion path.
 * Clock sampling on the timeout path only touches the radio latch. */
static inline void complete_page(struct Page *request, int status)
{
    PageCallback callback = request->complete;
    request->complete = NULL;
    callback(request->remote.peer.address, status);
}

static inline void page_check_timeout(struct Page *request)
{
    if (!request->complete)
        return;
    uint32_t now = classic_clock();
    if (classic_clock_ahead(now, request->timeout))
        complete_page(request, PAGE_EXPIRED);
}

static void page_received(RadioFrame *frame, FhsInfo *remote)
{
    unsigned rx = (~frame->rx_toggle) & 1;
    unsigned bank = frame->tx_toggle & 1;
    uint16_t status = frame->rx_status[rx];
    (void)frame->rx_header[rx];
    if (frame_flags(status) == FRAME_RX_GOOD)
        radio_gain(frame, true, 0);
    if (frame_packet_type(status) != PACKET_NULL)
        return;
    struct Page *request = page;
    unsigned type = PACKET_POLL;
    uint8_t procedure = FRAME_MASTER;
    if (request->substate == PAGE_REPLY) {
        discovery_alarm(PAGE_REPLY_SLOTS);
        procedure = FRAME_PAGE_REPLY;
        type = PACKET_FHS;
    } else if (request->substate == PAGE_FHS_ACK) {
        remote->lt_address = request->lt_address;
        radio_set_offset(frame, 0);
        request = page;
        radio_set_address(frame, request->address);
        radio_set_parity(frame, request->parity);
        frame->rx_toggle = 0;
        frame->rx_status_low |= FRAME_STATUS_BIT_4 | FRAME_STATUS_BIT_7;
        frame->rx_status_high |= FRAME_STATUS_BIT_4 | FRAME_STATUS_BIT_7;
        discovery_alarm(PAGE_ACK_SLOTS);
    }

    request = page;
    ++request->substate;
    radio_set_lt_address(frame, remote->lt_address);
    radio_set_format(frame, request->train, procedure);
    frame->link_control[bank] = FRAME_ENABLE | FRAME_CONTROL_BIT_4 | type;
    frame->link_control[bank ^ 1] = FRAME_ENABLE | type;
    radio_tx_clear(frame, bank);
    /* Keep the completed page through cancellation, even if the alarm
     * is handed to the next request before its callback runs. */
    request = page;
    if (request->substate >= PAGE_DONE) {
        discovery_cancel_alarm();
        remote->peer.clock_offset = 0;
        request->clock_offset = classic_device.clock_base;
        discovery_enable_link(frame, true);
        request->frame = NULL;
        if (request->complete)
            complete_page(request, 0);
        radio_open_link(frame, remote, LINK_ROLE_MASTER, 0);
    } else {
        page_check_timeout(request);
    }
}

static void inquiry_scan_received(RadioFrame *frame)
{
    unsigned bank = (~frame->rx_toggle) & 1;
    unsigned status = frame->rx_status[bank];
    if (frame_flags(status) != FRAME_RX_GOOD)
        return;
    if (frame_packet_type(status) == PACKET_NULL) {
        /* The clock latch may outlive this scan's ownership. */
        struct InquiryScan *scan = inquiry_scan;
        scan->substate = INQUIRY_SCAN_ANSWERED;
        scan->rx_clock = classic_clock();
    }
    radio_gain(frame, true, 0);
}

bool discovery_receive(RadioFrame *frame)
{
    /* The baseband owns both banks. Select the discovery owner before
     * sampling its toggles, status and (where present) packet header. */
    if (inquiry_scan && frame == inquiry_scan->frame) {
        inquiry_scan_received(frame);
    } else if (page_scan && frame == page_scan->frame) {
        scan_received(frame, &page_scan->remote);
    } else if (page && frame == page->frame) {
        page_received(frame, &page->remote);
    } else if (random_page && frame == random_page->frame) {
        unsigned bank = (~frame->rx_toggle) & 1;
        unsigned status = frame->rx_status[bank];
        (void)frame->rx_header[bank];
        random_page_received(frame, status);
    } else if (inquiry && frame == inquiry->frame) {
        unsigned bank = (~frame->rx_toggle) & 1;
        unsigned status = frame->rx_status[bank];
        inquiry_received(frame, status, frame->rx_header[bank]);
    } else {
        return false;
    }
    return true;
}

static uint8_t next_address(uint8_t current)
{
    uint8_t first = current + 1;
    if (first > LAST_LT_ADDRESS)
        first = 1;
    for (int address = first; address <= LAST_LT_ADDRESS; ++address) {
        if (!(baseband.addresses & (1u << address))) {
            baseband.addresses |= 1u << address;
            return address;
        }
    }
    return radio_allocate_address();
}

static void retry_page(void)
{
    struct Page *request = page;
    RadioFrame *frame = request->frame;
    unsigned bank = frame->tx_toggle & 1;
    uint32_t now = classic_clock();
    discovery_update_train(frame, &request->train, &request->train_clock, now, PAGE_TRAIN_SLOTS);
    /* Retire the LT_ADDR of the outgoing train before the current
     * page chooses a new address and regenerates its FHS packet. */
    radio_release_address(request->lt_address);
    request = page;
    request->lt_address = next_address(request->lt_address);
    radio_fhs(request->address, classic_device.device_class, request->lt_address, request->fhs);
    radio_set_format(frame, page->train, FRAME_PAGE);
    frame->link_control[bank] = FRAME_ENABLE | PACKET_FHS;
    radio_tx_clear(frame, bank);
    frame->tx_header[bank] = FRAME_HEADER_EMPTY;
    page->substate = PAGE_REPLY;
    discovery_alarm(TRAIN_ALARM_SLOTS);
    page_check_timeout(page);
}

void discovery_timeout(void)
{
    if (page_scan && page_scan->state == TURN_ACTIVE) {
        switch (page_scan->substate) {
            case PAGE_SCAN_POLL:
                discovery_accept_page();
                break;
            case PAGE_SCAN_ID:
                discovery_alarm(SCAN_RETRY_SLOTS);
                break;
            default:
                listen_for_page(NULL);
                break;
        }
    }
    if (inquiry_scan && inquiry_scan->state == TURN_ACTIVE) {
        inquiry_scan->state = TURN_PAUSED;
        radio_frame_suspend(inquiry_scan->frame);
        BT_CONTROL |= CONTROL_UPDATE;
    }
    if (inquiry && inquiry->state == TURN_ACTIVE)
        inquiry_timeout();
    if (page && page->state == TURN_ACTIVE)
        retry_page();
    if (random_page && random_page->state == TURN_ACTIVE)
        random_page_timeout();
}
