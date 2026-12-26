#include "bluetooth/random_page.h"
#include "bluetooth/access_code.h"
#include "bluetooth/bytes.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/exchange.h"
#include "bluetooth/format.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/radio_switch.h"
#include "bluetooth/radio_test.h"
#include "bluetooth/transport.h"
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
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(random_page->received);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(random_page->received);
    radio_rx_pointer(frame, 0, random_page->received);
    radio_rx_pointer(frame, 1, random_page->received);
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

enum {
    SEARCH_PROBE = 0,
    SEARCH_LISTEN = 2,
    SEARCH_REPLY = 4,
    SEARCH_ACCEPT = 5,
    SEARCH_DONE = 4,
    SEARCH_TIMEOUT = 239,
};
static const uint8_t search_frequencies[] = {0, 0, 78};

uint8_t radio_search_channel(uint8_t frequency)
{
    return radio_frequency_index(frequency);
}

static void search_offset(RadioFrame *frame, unsigned target)
{
    if (random_page->channel < 2)
        radio_set_offset(frame, 0);
    else if (random_page->channel == 2)
        radio_set_offset(frame, target - classic_clock());
}

static void send_address(RadioFrame *frame)
{
    int delta = (int)(frame->rx_bit & 1023) - 83;
    frame->bit_offset = delta < 0 ? delta + BT_SLOT_US : delta;
    unsigned phase = frame->rx_clock_low & 1;
    radio_frame_select(frame, delta < 0 ? phase : !phase);
    search_offset(frame, 11);
    random_page->found = SEARCH_REPLY;
    discovery_alarm(2);
    frame->link_control[0] = 0x4003;
    frame->link_control[1] = 0x4003;
    frame->tx_header[0] = 99;
    frame->tx_header[1] = 99;
    memset(random_page->response, 0, sizeof random_page->response);
    memcpy(random_page->response, random_page->address, 6);
    discovery_alarm(16);
}

void random_page_received(RadioFrame *frame, unsigned status)
{
    if (random_page->attempts == 0) {
        random_page->attempts = 1;
        send_address(frame);
    } else if (random_page->attempts == 1) {
        if ((status >> 8) == 0x8f) {
            random_page->found = SEARCH_ACCEPT;
            discovery_alarm(8);
        }
        random_page->attempts = 0;
    }
    radio_enable_rx(frame, 0);
    radio_enable_rx(frame, 1);
}

static void listen(RadioFrame *frame)
{
    random_page->found = SEARCH_LISTEN;
    frame->bit_offset = 0x4000;
    radio_frame_select(frame, 2);
    if (random_page->channel < 2)
        BT_CONTROL |= 1u << 19;
    else if (random_page->channel == 2)
        BT_CONTROL &= ~(1u << 19);
    search_offset(frame, 13);
    BT_TEST_PATTERN &= ~4u;
    BT_CONTROL |= 1u << 26;
    BT_CONTROL |= 1u << 31;
    discovery_alarm(16);
}

static void next_probe(RadioFrame *frame)
{
    random_page->found = SEARCH_PROBE;
    radio_frame_select(frame, 0);
    BT_CONTROL |= 1u << 19;
    BT_TEST_PATTERN |= 4;
    random_page->attempts = 0;
    for (unsigned i = 0; i < 4; ++i)
        random_page->response[i] = random_page->remote.peer.parity[i];
    frame->link_control[0] = 0x4004;
    frame->link_control[1] = 0x4004;
    frame->tx_header[0] = sizeof random_page->response;
    frame->tx_header[1] = sizeof random_page->response;
    if (++random_page->channel >= sizeof search_frequencies)
        random_page->channel = 0;
    unsigned channel = radio_search_channel(search_frequencies[random_page->channel]);
    frame->rx_frequency = channel;
    frame->tx_frequency = channel;
    BT_CONTROL |= 1u << 31;
    discovery_alarm(64);
}

static void accept_response(RadioFrame *frame)
{
    unsigned bank = frame->tx_toggle & 1;
    radio_frame_suspend(frame);
    discovery_cancel_alarm();
    FhsInfo *remote = &random_page->remote;
    const uint8_t *packet = random_page->received;
    remote->lt_address = packet[0];
    memcpy(remote->peer.address, packet + 1, sizeof remote->peer.address);
    remote->peer.clock = (bt_read32(packet, 13) & 0x1fffffff) >> 2;
    remote->peer.clock_offset = remote->peer.clock - radio_rx_clock(frame);
    frame->window = BT_RX_WINDOW;
    int delta = (int)(frame->rx_bit & 1023) - 88;
    frame->bit_offset = delta < 0 ? delta + BT_SLOT_US : delta;
    if (delta < 0)
        ++remote->peer.clock_offset;
    radio_access_parity(remote->peer.parity, remote->peer.address);
    radio_set_lt_address(frame, remote->lt_address);
    radio_set_offset(frame, remote->peer.clock_offset);
    radio_set_address(frame, remote->peer.address);
    radio_set_parity(frame, remote->peer.parity);
    radio_set_format(frame, 0, 3);
    frame->link_control[bank] = 0x4010;
    frame->link_control[bank ^ 1] = 0x4000;
    frame->tx_header[bank] = 2;
    random_page->state = SEARCH_DONE;
    frame->rx_toggle = 0;
    discovery_enable_link(frame, false);
    random_page->frame = NULL;
    BT_TEST_PATTERN &= ~4u;
    BT_CONTROL &= ~(1u << 19);
    BT_CONTROL &= ~(1u << 16);
    BT_CONTROL |= 1u << 31;
    unsigned phase = remote->peer.clock_offset & 1;
    radio_open_link(frame, remote, 1, frame->bit_offset);
    radio_frame_phase(frame, phase);
}

void random_page_timeout(void)
{
    RadioFrame *frame = random_page->frame;
    switch (random_page->found) {
        case SEARCH_PROBE:
            listen(frame);
            break;
        case SEARCH_LISTEN:
            next_probe(frame);
            break;
        case SEARCH_REPLY:
            search_offset(frame, 10);
            random_page->found = SEARCH_LISTEN;
            discovery_alarm(16);
            break;
        case SEARCH_ACCEPT:
            accept_response(frame);
            break;
    }
    if (random_page && random_page->timeout &&
        classic_clock_ahead(classic_clock(), random_page->timeout)) {
        radio_stop_random_page();
        /* The firmware computes the event address from the global
         * after cancellation has cleared it. Keep that bus address. */
        uintptr_t address =
            (uintptr_t)random_page + offsetof(struct RandomPage, remote.peer.address);
        lmp_emit_event(SEARCH_TIMEOUT, page_complete_fields, 4, 0, (const uint8_t *)address, 1, 0);
    }
}
