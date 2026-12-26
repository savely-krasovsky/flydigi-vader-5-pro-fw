#include "bluetooth/discovery.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/classic_port.h"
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
    CLOCK_WRAP = 1 << 27,
};

CLASSIC_RF_CODE void discovery_alarm(unsigned delay)
{
    BT_INTERRUPT_CLEAR |= BT_DISCOVERY_ALARM;
    BT_DISCOVERY_CLOCK = classic_latch_clock() + delay;
    BT_INTERRUPT_MASK |= BT_DISCOVERY_ALARM;
}

void discovery_enable_link(RadioFrame *frame, bool initiator)
{
    frame->buffer_control &= ~0xf00u;
    frame->buffer_control |= initiator << 8;
    frame->buffer_control &= ~32u;
    frame->buffer_control |= 3;
    frame->tx_control[0] |= 1;
    frame->tx_control[1] |= 1;
}

static void answer_scan(RadioFrame *frame, unsigned bank, unsigned format)
{
    ++page_scan->substate;
    frame->mode = page_scan->remote.lt_address;
    radio_set_format(frame, page_scan->train, format);
    frame->link_control[bank] = 0x4010;
    frame->link_control[bank ^ 1] = 0x4000;
    frame->tx_header[bank] = FHS;
    if (page_scan->substate >= 3) {
        discovery_cancel_alarm();
        page_scan->state = CONNECTED;
        discovery_enable_link(frame, false);
        page_scan->frame = NULL;
        radio_open_link(frame, &page_scan->remote, 1, page_scan->bit_offset);
    }
}

static void scan_received(RadioFrame *frame)
{
    unsigned rx = (~frame->rx_toggle) & 1;
    unsigned bank = frame->tx_toggle & 1;
    unsigned status = frame->rx_status[rx];
    if ((status >> 8) != RX_GOOD)
        return;
    radio_gain(frame, true, 0);
    unsigned format = 3;
    switch (page_scan->substate) {
        case 0:
            radio_frame_phase(frame, 2);
            frame->window = 440;
            discovery_sync_bit(frame);
            discovery_alarm(16);
            format = 7;
            break;
        case 1: {
            if ((status & 15) != FHS)
                return;
            FhsInfo *remote = discovery_read_fhs(&page_scan->remote, page_scan->fhs);
            remote->peer.clock_offset = remote->peer.clock - radio_rx_clock(frame);
            frame->window = BT_RX_WINDOW;
            page_scan->rx_bit = discovery_sync_bit(frame);
            if (page_scan->rx_bit < 88)
                remote->peer.clock_offset++;
            radio_set_offset(frame, remote->peer.clock_offset);
            radio_set_address(frame, remote->peer.address);
            radio_set_parity(frame, remote->peer.parity);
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
    answer_scan(frame, bank, format);
}

static void complete_page(struct Page *request, int status)
{
    PageCallback callback = request->complete;
    if (callback) {
        request->complete = NULL;
        callback(request->remote.peer.address, status);
    }
}

static void page_check_timeout(void)
{
    struct Page *request = page;
    if (!request->complete)
        return;
    uint32_t now = classic_clock();
    if (classic_clock_ahead(now, request->timeout))
        complete_page(request, PAGE_EXPIRED);
}

static void page_received(RadioFrame *frame)
{
    unsigned rx = (~frame->rx_toggle) & 1;
    unsigned bank = frame->tx_toggle & 1;
    unsigned status = frame->rx_status[rx];
    (void)frame->rx_header[rx];
    if ((status >> 8) == RX_GOOD)
        radio_gain(frame, true, 0);
    if (status & 15)
        return;
    unsigned format = 2, type = 1;
    FhsInfo *remote = &page->remote;
    if (!page->substate) {
        discovery_alarm(16);
        format = 6;
        type = FHS;
    } else if (page->substate == 1) {
        remote->lt_address = page->lt_address;
        radio_set_offset(frame, 0);
        radio_set_address(frame, page->address);
        radio_set_parity(frame, page->parity);
        frame->rx_toggle = 0;
        frame->rx_status[0] |= 0x90;
        frame->rx_status[1] |= 0x90;
        discovery_alarm(32);
    }

    ++page->substate;
    radio_set_lt_address(frame, remote->lt_address);
    radio_set_format(frame, page->train, format);
    frame->link_control[bank] = 0x4010 | type;
    frame->link_control[bank ^ 1] = 0x4000 | type;
    radio_tx_clear(frame, bank);
    if (page->substate < 3) {
        page_check_timeout();
        return;
    }
    discovery_cancel_alarm();
    remote->peer.clock_offset = 0;
    page->clock_offset = classic_device.clock_base;
    discovery_enable_link(frame, true);
    page->frame = NULL;
    complete_page(page, 0);
    radio_open_link(frame, remote, 0, 0);
}

bool discovery_receive(RadioFrame *frame)
{
    /* The baseband owns both banks. Select the discovery owner before
     * sampling its toggles, status and (where present) packet header. */
    if (inquiry_scan && frame == inquiry_scan->frame) {
        unsigned bank = (~frame->rx_toggle) & 1;
        unsigned status = frame->rx_status[bank];
        if ((status >> 8) == RX_GOOD) {
            if (!(status & 15)) {
                inquiry_scan->substate = 1;
                inquiry_scan->rx_clock = classic_clock();
            }
            radio_gain(frame, true, 0);
        }
    } else if (page_scan && frame == page_scan->frame) {
        scan_received(frame);
    } else if (page && frame == page->frame) {
        page_received(frame);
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

/* At equal timestamps the controller counts a full clock revolution. */
void discovery_update_train(RadioFrame *frame, uint8_t *train, uint32_t *last, uint32_t now,
                            unsigned period)
{
    unsigned elapsed = now - *last;
    if (now <= *last)
        elapsed += CLOCK_WRAP;
    if (elapsed > period) {
        *last = now;
        *train = !*train;
        frame->format = (frame->format & 0x7f) | (*train << 7);
    }
}

static uint8_t next_address(uint8_t current)
{
    unsigned first = current < 7 ? current + 1 : 1;
    for (unsigned address = first; address <= 7; ++address) {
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
    page_check_timeout();
}

void discovery_timeout(void)
{
    if (page_scan && page_scan->state == ACTIVE) {
        if (!page_scan->substate)
            discovery_alarm(20);
        else if (page_scan->substate == 2)
            discovery_accept_page();
        else
            listen_for_page(NULL);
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
