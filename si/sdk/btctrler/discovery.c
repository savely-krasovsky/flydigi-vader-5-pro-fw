#include "sdk/btctrler/discovery.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/capabilities.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/classic_port.h"
#include "sdk/btctrler/discovery_port.h"
#include "sdk/btctrler/handoff.h"
#include "sdk/btctrler/lmp_scan.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_idle.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/slots.h"
#include "driver/br23.h"
#include <string.h>

void radio_release_address(uint8_t address)
{
    baseband.addresses &= ~(1u << address);
}

void radio_stop_page(bool release_address)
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

void radio_cancel_page(void)
{
    radio_stop_page(true);
}

static const int8_t scan_gains[] = {8, 8, 21, 21, 27, 27};

void radio_scan_gain(RadioFrame *frame, uint8_t *index)
{
    uint8_t next = *index + 1;
    if (next >= sizeof scan_gains)
        next = 0;
    *index = next;
    radio_gain(frame, false, scan_gains[next]);
}

static unsigned send_page(RadioActivity *activity)
{
    (void)activity;
    struct Page *request = page;
    RadioFrame *frame = request->frame;
    if (!frame)
        return 0;
    unsigned tx = frame->tx_toggle & 1;
    request->substate = PAGE_REPLY;
    request->clock_offset = classic_device.clock_base;
    radio_set_offset(frame, (int32_t)request->remote.peer.clock_offset);
    radio_set_address(frame, request->remote.peer.address);
    radio_set_parity(frame, request->remote.peer.parity);
    frame->mode = 0;
    frame->window = PAGE_WINDOW_US;
    /* The transmit bank keeps the original FHS buffer. The train and
     * gain settings belong to the page active after the DMA update. */
    radio_tx_pointer(frame, tx, request->fhs);
    radio_set_format(frame, page->train, FRAME_PAGE);
    frame->link_control[tx] = FRAME_ENABLE | PACKET_FHS;
    frame->link_control[tx ^ 1] = FRAME_ENABLE | PACKET_POLL;
    radio_tx_clear(frame, tx);
    radio_tx_clear(frame, tx ^ 1);
    frame->tx_header[tx] = FRAME_HEADER_EMPTY;
    frame->tx_header[tx ^ 1] = FRAME_HEADER_EMPTY;
    radio_scan_gain(frame, &page->agc);
    radio_frame_select(frame, SLOTS_EVEN);
    page->state = TURN_ACTIVE;
    discovery_alarm(TRAIN_ALARM_SLOTS);
    return 0;
}

static unsigned pause_page(RadioActivity *activity)
{
    RadioFrame *frame = page->frame;
    if (frame) {
        page->state = TURN_PAUSED;
        radio_frame_suspend(frame);
        BT_CONTROL |= CONTROL_UPDATE;
        discovery_cancel_alarm();
        if (page->random)
            activity->slots = random_turn();
    }
    return 0;
}

static const ActivityOps page_ops = {send_page, pause_page};
/* How often a page repeats its train, for the scan repetition modes R0 to R2. */
static const uint16_t train_repetitions[] = {1, 128, 256};

static void start_page(uint8_t repetition, uint32_t peer_offset, uint16_t timeout)
{
    if (page)
        return;
    if (radio_active_links() >= BR_EDR_LINKS)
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

    request->substate = PAGE_REPLY;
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
    request->state = TURN_PENDING;
    radio_fhs(request->address, classic_device.device_class, request->lt_address, request->fhs);
    baseband.state |= BASEBAND_PAGING;
    activity_init(&request->activity, RADIO_PAGE, DISCOVERY_SLOTS, 1, &page_ops);
    radio_idle_disable();
    activity_add(&page->activity);
}

void radio_start_page(uint8_t repetition, uint32_t offset)
{
    /* HCI gives bits 16 to 2 of the peer's clock and a flag above them. */
    enum { CLOCK_OFFSET_VALID = 1 << 15 };
    uint16_t peer_offset = offset & CLOCK_OFFSET_VALID ? (uint16_t)(offset << 1) : 0;
    uint16_t timeout = classic_device.page_timeout;
    start_page(repetition, peer_offset, timeout);
}
