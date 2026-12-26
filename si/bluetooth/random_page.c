#include "bluetooth/random_page.h"
#include "bluetooth/access_code.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_sleep.h"
#include "driver/br23.h"
#include "system/interrupt.h"
#include <string.h>

enum { SEARCH_PENDING = 1, SEARCH_ACTIVE = 2, SEARCH_PAUSED = 3 };

static unsigned search_start(RadioActivity *activity)
{
    (void)activity;

    RadioFrame *frame = random_page->frame;
    if (!frame)
        return 0;
    random_page->attempts = 0;
    random_page->found = 0;
    random_page->clock_offset = classic_device.clock_base;
    radio_set_offset(frame, random_page->remote.peer.clock_offset);
    radio_set_address(frame, random_page->remote.peer.address);
    radio_set_parity(frame, random_page->remote.peer.parity);
    frame->mode = 0;
    frame->window = 0x8010;
    frame->bit_offset = 0x4000;
    radio_tx_pointer(frame, 0, random_page->response);
    radio_tx_pointer(frame, 1, random_page->response);
    frame->format = (frame->format & 0x60) | 2;
    frame->link_control[0] = 0x4004;
    frame->link_control[1] = 0x4004;
    frame->tx_header[0] = sizeof random_page->response;
    frame->tx_header[1] = sizeof random_page->response;
    frame->tx_control[0] &= ~1u;
    frame->tx_control[1] &= ~1u;
    random_page->channel = 0;
    BT_TEST_PATTERN &= ~1u;
    BT_TEST_PATTERN |= 4;
    BT_CONTROL |= 1u << 19;
    BT_CONTROL |= 1u << 16;
    frame->rx_frequency = 0;
    frame->tx_frequency = 0;
    radio_scan_gain(frame, &random_page->agc);
    radio_frame_select(frame, 2);
    random_page->state = SEARCH_ACTIVE;
    discovery_alarm(64);
    return 0;
}

static unsigned search_pause(RadioActivity *activity)
{
    (void)activity;
    RadioFrame *frame = random_page->frame;
    if (frame) {
        random_page->state = SEARCH_PAUSED;
        radio_frame_suspend(frame);
        BT_CONTROL |= 1u << 31;
        discovery_cancel_alarm();
    }
    return 0;
}

static const ActivityOps search_ops = {search_start, search_pause};

void radio_random_page(const uint8_t *address, uint32_t timeout_ms)
{
    if (random_page)
        return;
    unsigned active = 0;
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
    random_page = bt_malloc(sizeof *random_page);
    if (!random_page) {
        radio_frame_release(frame);
        return;
    }
    radio_frame_power(frame, 4);
    discovery_prepare_fhs(frame, random_page->received);
    memcpy(random_page->remote.peer.address, address, 6);
    memcpy(random_page->address, hci_info.address, 6);
    radio_access_parity(random_page->remote.peer.parity, address);
    radio_access_parity(random_page->parity, hci_info.address);
    /* Vendor search complements only the low 32 of the 34 parity bits. */
    for (unsigned i = 0; i < 4; ++i)
        random_page->remote.peer.parity[i] ^= 0xff;
    random_page->found = 0;
    random_page->lt_address = radio_allocate_address();
    random_page->clock_offset = classic_device.clock_base;
    random_page->frame = frame;
    random_page->state = SEARCH_PENDING;
    memset(random_page->response, 0, sizeof random_page->response);
    memcpy(random_page->response, random_page->remote.peer.parity, 4);
    if (timeout_ms)
        random_page->timeout = classic_clock_add(classic_clock(), timeout_ms * 1000 / BT_SLOT_US);
    baseband.state |= 0x80;
    random_page->activity.kind = RADIO_TWS_SEARCH;
    random_page->activity.slots = 100;
    random_page->activity.quota = 1;
    random_page->activity.priority = 1;
    random_page->activity.ops = &search_ops;
    random_page->activity.profile = 1;
    radio_idle_disable();
    activity_add(&random_page->activity);
}

void radio_stop_random_page(void)
{
    interrupt_lock();
    if (random_page) {
        radio_release_address(random_page->lt_address);
        BT_TEST_PATTERN &= ~4u;
        BT_CONTROL &= ~(1u << 19);
        BT_CONTROL &= ~(1u << 16);
        activity_remove(&random_page->activity);
        radio_idle_enable();
        baseband.state &= ~0x80u;
        if (random_page->frame)
            radio_frame_release(random_page->frame);
        bt_free(random_page);
        random_page = NULL;
    }
    interrupt_unlock();
}
