#pragma code_seg(".text.classic_rf_code.receive")

#include "bluetooth/random_page.h"
#include "bluetooth/access_code.h"
#include "bluetooth/discovery_irq.h"
#include "bluetooth/exchange.h"
#include "bluetooth/format.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/radio_switch.h"
#include "bluetooth/radio_test.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"
#include "reconstruction/catalog.h"
#include <string.h>

enum {
    SEARCH_PROBE = 0,
    SEARCH_LISTEN = 2,
    SEARCH_REPLY = 4,
    SEARCH_ACCEPT = 5,
    SEARCH_TIMEOUT = 239,
};
static const uint8_t search_frequencies[] = {0, 0, 78};

static inline void search_offset(RadioFrame *frame, uint8_t channel, unsigned target)
{
    if (channel < 2)
        radio_set_offset(frame, 0);
    else if (channel == 2)
        radio_set_offset(frame, target - classic_clock());
}

static void send_address(RadioFrame *frame)
{
    (void)frame_clock_offset(frame);
    int delta = (int)(frame->rx_bit & 1023) - 83;
    uint8_t channel = random_page->channel;
    frame->bit_offset = delta < 0 ? delta + BT_SLOT_US : delta;
    unsigned phase = frame->rx_clock_low & 1;
    radio_frame_select(frame, delta < 0 ? phase : !phase);
    search_offset(frame, channel, 11);
    random_page->found = SEARCH_REPLY;
    discovery_alarm(2);
    /* The channel belongs to the incoming slot. Both TX banks belong
     * to the frame selected when the response alarm is armed. */
    frame = random_page->frame;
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
    uint8_t channel = random_page->channel;
    frame->bit_offset = 0x4000;
    radio_frame_select(frame, 2);
    if (channel < 2)
        BT_CONTROL |= 1u << 19;
    else if (channel == 2)
        BT_CONTROL &= ~(1u << 19);
    search_offset(frame, channel, 13);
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

static void accept_response(struct RandomPage *request)
{
    RadioFrame *frame = request->frame;
    FhsInfo *remote = &request->remote;
    unsigned bank = frame->tx_toggle & 1;
    radio_frame_suspend(frame);
    discovery_cancel_alarm();
    const uint8_t *packet = random_page->received;
    remote->lt_address = packet[0];
    memcpy(remote->peer.address, packet + 1, sizeof remote->peer.address);
    /* The vendor response packs a 27-bit clock starting at bit 2. */
    const uint8_t *clock = random_page->received + 13;
    uint32_t encoded = (clock[3] & 0x1f) << 24 | clock[2] << 16 | clock[1] << 8 | clock[0];
    remote->peer.clock = encoded >> 2;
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
    radio_write_format(frame, 3);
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
            search_offset(frame, random_page->channel, 10);
            random_page->found = SEARCH_LISTEN;
            discovery_alarm(16);
            break;
        case SEARCH_ACCEPT:
            accept_response(random_page);
            break;
    }
    /* Keep the request sampled before the clock latch. The deadline
     * itself can change while the hardware supplies the current time. */
    struct RandomPage *pending = random_page;
    if (!pending || !pending->timeout)
        return;
    uint32_t now = classic_clock();
    if (classic_clock_ahead(now, pending->timeout)) {
        radio_stop_random_page();
        /* The firmware computes the event address from the global
         * after cancellation has cleared it. Keep that bus address. */
        uintptr_t address =
            (uintptr_t)random_page + offsetof(struct RandomPage, remote.peer.address);
        lmp_emit_event(SEARCH_TIMEOUT, catalog.page_complete_fields, 4, 0, (const uint8_t *)address,
                       1, 0);
    }
}
