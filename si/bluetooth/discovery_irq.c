#pragma code_seg(".text.classic_rf_code.receive")

#include "bluetooth/discovery_irq.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/exchange.h"
#include "bluetooth/inquiry.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/radio_switch.h"
#include "bluetooth/random_page.h"
#include "driver/br23.h"

enum {
    ACTIVE = 2,
    SUSPENDED = 3,
    CONNECTED = 4,
    RX_GOOD = 0x8f,
    FHS = 2,
};

static void answer_scan(RadioFrame *frame, const FhsInfo *peer, unsigned bank, unsigned format)
{
    /* The alarm can promote another scan. Advance the current request,
     * but reply to the peer selected with the receive descriptor. */
    struct PageScan *scan = page_scan;
    ++scan->substate;
    frame->mode = peer->lt_address;
    radio_set_format(frame, scan->train, format);
    frame->link_control[bank] = 0x4010;
    frame->link_control[bank ^ 1] = 0x4000;
    frame->tx_header[bank] = FHS;
    scan = page_scan;
    if (scan->substate >= 3) {
        discovery_cancel_alarm();
        scan->state = CONNECTED;
        discovery_enable_link(frame, false);
        scan->frame = NULL;
        radio_open_link(frame, peer, 1, scan->bit_offset);
    }
}

static void scan_received(RadioFrame *frame, FhsInfo *peer)
{
    unsigned rx = (~frame->rx_toggle) & 1;
    unsigned bank = frame->tx_toggle & 1;
    unsigned status = frame->rx_status[rx];
    unsigned flags = status >> 8;
    /* Compare the high byte independently of the packet type. */
    __asm__("" : "+r"(flags));
    if (flags != RX_GOOD)
        return;
    radio_gain(frame, true, 0);
    struct PageScan *scan = page_scan;
    unsigned format;
    switch (scan->substate) {
        case 0:
            radio_frame_phase(frame, 2);
            frame->window = 440;
            discovery_sync_bit(frame);
            discovery_alarm(16);
            format = 7;
            goto reply;
        case 1: {
            if ((status & 15) != FHS)
                return;
            uint32_t clock = discovery_read_fhs(peer, scan->fhs)->peer.clock;
            peer->peer.clock_offset = clock - radio_rx_clock(frame);
            frame->window = BT_RX_WINDOW;
            scan->rx_bit = discovery_sync_bit(frame);
            if (scan->rx_bit < 88)
                peer->peer.clock_offset++;
            radio_set_offset(frame, peer->peer.clock_offset);
            radio_set_address(frame, peer->peer.address);
            radio_set_parity(frame, peer->peer.parity);
            discovery_alarm(2);
            break;
        }
        case 2:
            discovery_accept_page();
            break;
        case 3:
            frame->rx_toggle = 0;
            break;
        default:
            return;
    }
    /* FHS, accept and toggle replies retain the sampled status through this join. */
    format = 3;
    __asm__ volatile("" : : "r"(status));
reply:
    answer_scan(frame, peer, bank, format);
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
    register uint16_t status __asm__("r7") = frame->rx_status[rx];
    (void)frame->rx_header[rx];
    uint8_t flags = status >> 8;
    if (flags == RX_GOOD)
        radio_gain(frame, true, 0);
    if (status & 15)
        return;
    /* Sample the page owner with the bank retained across the alarm. */
    register unsigned selected __asm__("r12") = bank;
    register struct Page *request __asm__("r1") = page;
    __asm__ volatile("" : : "r"(selected), "r"(request));
    unsigned type = 1;
    register unsigned format __asm__("r8") = 2;
    if (!request->substate) {
        discovery_alarm(16);
        format = 6;
        type = FHS;
    } else if (request->substate == 1) {
        remote->lt_address = request->lt_address;
        radio_set_offset(frame, 0);
        request = page;
        radio_set_address(frame, request->address);
        radio_set_parity(frame, request->parity);
        frame->rx_toggle = 0;
        frame->rx_status_low |= 0x90;
        frame->rx_status_high |= 0x90;
        discovery_alarm(32);
    }

    request = page;
    ++request->substate;
    radio_set_lt_address(frame, remote->lt_address);
    __asm__ volatile("" : : "r"(format));
    radio_set_format(frame, request->train, format);
    /* Retain the sampled status through programming the transmit format. */
    __asm__ volatile("" : : "r"(status));
    frame->link_control[bank] = 0x4010 | type;
    frame->link_control[bank ^ 1] = 0x4000 | type;
    radio_tx_clear(frame, bank);
    /* Keep the completed page through cancellation, even if the alarm
     * is handed to the next request before its callback runs. */
    request = page;
    if (request->substate >= 3) {
        discovery_cancel_alarm();
        remote->peer.clock_offset = 0;
        request->clock_offset = classic_device.clock_base;
        discovery_enable_link(frame, true);
        request->frame = NULL;
        if (request->complete)
            complete_page(request, 0);
        radio_open_link(frame, remote, 0, 0);
    } else {
        page_check_timeout(request);
    }
}

/* Retain the scan descriptor before sampling the active frame. */
static inline FhsInfo *active_peer(struct PageScan *scan, RadioFrame *frame)
{
    if (!scan)
        return NULL;
    register FhsInfo *peer __asm__("r9") = &scan->remote;
    __asm__ volatile("" : : "r"(peer));
    return scan->frame == frame ? peer : NULL;
}

bool discovery_receive(RadioFrame *frame)
{
    FhsInfo *peer;
    /* The baseband owns both banks. Select the discovery owner before
     * sampling its toggles, status and (where present) packet header. */
    if (inquiry_scan && frame == inquiry_scan->frame) {
        unsigned bank = (~frame->rx_toggle) & 1;
        unsigned status = frame->rx_status[bank];
        unsigned flags = status >> 8;
        __asm__("" : "+r"(flags));
        if (flags == RX_GOOD) {
            if (!(status & 15)) {
                /* The clock latch may outlive this scan's ownership. */
                struct InquiryScan *scan = inquiry_scan;
                scan->substate = 1;
                scan->rx_clock = classic_clock();
            }
            radio_gain(frame, true, 0);
        }
    } else if ((peer = active_peer(page_scan, frame)) != NULL) {
        scan_received(frame, peer);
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
    if (first > 7)
        first = 1;
    for (int address = first; address <= 7; ++address) {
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
    discovery_update_train(frame, &request->train, &request->train_clock, now, 2048);
    /* Retire the LT_ADDR of the outgoing train before the current
     * page chooses a new address and regenerates its FHS packet. */
    radio_release_address(request->lt_address);
    request = page;
    request->lt_address = next_address(request->lt_address);
    radio_fhs(request->address, classic_device.device_class, request->lt_address, request->fhs);
    radio_set_format(frame, page->train, 4);
    frame->link_control[bank] = 0x4002;
    radio_tx_clear(frame, bank);
    frame->tx_header[bank] = FHS;
    page->substate = 0;
    discovery_alarm(18);
    page_check_timeout(page);
}

void discovery_timeout(void)
{
    if (page_scan && page_scan->state == ACTIVE) {
        switch (page_scan->substate) {
            case 2:
                discovery_accept_page();
                break;
            case 0:
                discovery_alarm(20);
                break;
            default:
                listen_for_page(NULL);
                break;
        }
    }
    if (inquiry_scan && inquiry_scan->state == ACTIVE) {
        inquiry_scan->state = SUSPENDED;
        radio_frame_suspend(inquiry_scan->frame);
        BT_CONTROL |= 1u << 31;
    }
    if (inquiry && inquiry->state == ACTIVE)
        inquiry_timeout();
    if (page && page->state == ACTIVE)
        retry_page();
    if (random_page && random_page->state == ACTIVE)
        random_page_timeout();
}
