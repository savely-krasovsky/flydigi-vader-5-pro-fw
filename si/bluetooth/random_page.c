#include "bluetooth/random_page.h"
#include "bluetooth/access_code.h"
#include "bluetooth/bulk_pool.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/discovery_irq.h"
#include "bluetooth/discovery_port.h"
#include "bluetooth/exchange.h"
#include "bluetooth/handoff.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/radio_switch.h"
#include "bluetooth/slots.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"
#include <string.h>

enum {
    SEARCH_PROBE = 0,
    SEARCH_LISTEN = 2,
    SEARCH_REPLY = 4,
    SEARCH_ACCEPT = 5,
    SEARCH_TIMEOUT = 239,
};
static const uint8_t search_frequencies[] = {0, 0, 78};

static inline void search_offset(RadioFrame *frame, unsigned channel, unsigned target)
{
    if (!(channel & 0xfe))
        radio_set_offset(frame, 0);
    else if (channel == 2)
        radio_set_offset(frame, target - classic_clock());
}

static void send_address(RadioFrame *frame)
{
    (void)frame_clock_offset(frame);
    int delta = (int)(frame->rx_bit & 1023) - 83;
    uint8_t channel = random_page->channel;
    /* Crossing the slot boundary changes the phase. Read the clock
     * only after programming the corrected bit offset. */
    /* Both clock paths share the two phase selections. */
    unsigned phase;
    if (delta >= 0) {
        frame->bit_offset = delta;
        if (!(frame->rx_clock_low & 1))
            goto phase_one;
    } else {
        frame->bit_offset = delta + BT_SLOT_US;
        if (frame->rx_clock_low & 1)
            goto phase_one;
    }
    phase = 0;
    goto select_phase;
phase_one:
    phase = 1;
select_phase:
    radio_frame_select(frame, phase);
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

static void listen(struct RandomPage *request)
{
    request->found = SEARCH_LISTEN;
    RadioFrame *frame = request->frame;
    unsigned channel = request->channel;
    frame->bit_offset = 0x4000;
    radio_frame_select(frame, 2);
    if (!(channel & 0xfe)) {
        BT_CONTROL |= 1u << 19;
        radio_set_offset(frame, 0);
    } else if (channel == 2) {
        BT_CONTROL &= ~(1u << 19);
        radio_set_offset(frame, 13 - classic_clock());
    }
    BT_TEST_PATTERN &= ~4u;
    BT_CONTROL |= 1u << 26;
    BT_CONTROL |= 1u << 31;
    discovery_alarm(16);
}

static void next_probe(struct RandomPage *request)
{
    request->found = SEARCH_PROBE;
    RadioFrame *frame = request->frame;
    radio_frame_select(frame, 0);
    BT_CONTROL |= 1u << 19;
    BT_TEST_PATTERN |= 4;
    random_page->attempts = 0;
    random_page->response[0] = random_page->remote.peer.parity[0];
    random_page->response[1] = random_page->remote.peer.parity[1];
    random_page->response[2] = random_page->remote.peer.parity[2];
    random_page->response[3] = random_page->remote.peer.parity[3];
    frame->link_control[0] = 0x4004;
    frame->link_control[1] = 0x4004;
    frame->tx_header[0] = sizeof random_page->response;
    frame->tx_header[1] = sizeof random_page->response;
    uint8_t next = random_page->channel + 1;
    if (next >= sizeof search_frequencies)
        next = 0;
    random_page->channel = next;
    unsigned channel = radio_search_channel(search_frequencies[next]);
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
    /* The owner sampled after the address copy supplies the clock and
     * relinquishes the frame. The 27-bit clock starts at bit 2. */
    struct RandomPage *owner = random_page;
    const uint8_t *clock = owner->received + 13;
    uint32_t encoded =
        (((uint32_t)clock[3] << 24) & 0x1f000000) | clock[2] << 16 | clock[1] << 8 | clock[0];
    remote->peer.clock = encoded >> 2;
    remote->peer.clock_offset = remote->peer.clock - radio_rx_clock(frame);
    frame->window = BT_RX_WINDOW;
    unsigned bit = frame->rx_bit & 1023;
    unsigned shift = bit < 88 ? BT_SLOT_US - 88 : 1024 - 88;
    frame->bit_offset = (bit + shift) & 1023;
    if (bit < 88)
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
    owner->state = SEARCH_DONE;
    frame->rx_toggle = 0;
    discovery_enable_link(frame, false);
    owner->frame = NULL;
    BT_TEST_PATTERN &= ~4u;
    BT_CONTROL &= ~(1u << 19);
    BT_CONTROL &= ~(1u << 16);
    BT_CONTROL |= 1u << 31;
    /* Opening the link releases the request. The phase comes from the
     * same physical byte of the static TX pool after the handoff, even
     * when another allocation already occupies this slot. */
    const uint8_t *pool = (const uint8_t *)acl_tx_pool;
    size_t phase = (uintptr_t)&remote->peer.clock_offset_low - (uintptr_t)pool;
    radio_open_link(frame, remote, 1, frame->bit_offset);
    if (pool[phase] & 1)
        radio_frame_phase(frame, 1);
    else
        radio_frame_phase(frame, 0);
}

void random_page_timeout(void)
{
    struct RandomPage *request = random_page;
    switch (request->found) {
        case SEARCH_PROBE:
            listen(request);
            break;
        case SEARCH_LISTEN:
            next_probe(request);
            break;
        case SEARCH_REPLY:
            search_offset(request->frame, request->channel, 10);
            random_page->found = SEARCH_LISTEN;
            discovery_alarm(16);
            break;
        case SEARCH_ACCEPT:
            accept_response(request);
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
        lmp_emit_event(SEARCH_TIMEOUT, page_complete_fields, 4, 0, (const uint8_t *)address, 1, 0);
    }
}

static unsigned search_start(RadioActivity *activity)
{
    (void)activity;

    struct RandomPage *request = random_page;
    RadioFrame *frame = request->frame;
    if (!frame)
        return 0;
    /* Search programs both banks after sampling the active transmitter. */
    (void)frame->tx_toggle;
    request->attempts = 0;
    request->found = 0;
    request->clock_offset = classic_device.clock_base;
    radio_set_offset(frame, request->remote.peer.clock_offset);
    radio_set_address(frame, request->remote.peer.address);
    radio_set_parity(frame, request->remote.peer.parity);
    frame->mode = 0;
    frame->window = 0x8010;
    frame->bit_offset = 0x4000;
    radio_tx_pointer(frame, 0, request->response);
    radio_tx_pointer(frame, 1, random_page->response);
    frame->format = (frame->format & 0x60) | 2;
    frame->link_control[0] = 0x4004;
    frame->link_control[1] = 0x4004;
    frame->tx_header[0] = sizeof random_page->response;
    frame->tx_header[1] = sizeof random_page->response;
    frame->tx_control[0] &= ~1u;
    frame->tx_control[1] &= ~1u;
    request = random_page;
    request->channel = 0;
    BT_TEST_PATTERN &= ~1u;
    BT_TEST_PATTERN |= 4;
    BT_CONTROL |= 1u << 19;
    BT_CONTROL |= 1u << 16;
    frame->rx_frequency = 0;
    frame->tx_frequency = 0;
    radio_scan_gain(frame, &request->agc);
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

const ActivityOps search_ops = {search_start, search_pause};
