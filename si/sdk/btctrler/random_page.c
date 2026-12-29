#include "sdk/btctrler/random_page.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/bulk_pool.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/discovery_irq.h"
#include "sdk/btctrler/discovery_port.h"
#include "sdk/btctrler/discovery_rx.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/handoff.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_scan.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_link.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/radio_switch.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/transport.h"
#include "driver/br23.h"
#include <string.h>

/* When the alarm rings. A step sets the short one first and replaces it at its end. */
enum {
    PROBE_SLOTS = 64,
    LISTEN_SLOTS = 16,
    REPLY_START_SLOTS = 2,
    REPLY_SLOTS = 16,
    ACCEPT_SLOTS = 8,
};

/* The search steps through three channels. On the last one the clock offset is
 * chosen so that the clock of the frame starts from a fixed value. Unknown why. */
enum { LAST_CHANNEL = 2, CLOCK_LISTEN = 13, CLOCK_REPLY = 11, CLOCK_NEXT = 10 };

/* rx_bit of a probe that starts together with its slot. */
enum { PROBE_EDGE_US = 83 };

/* A bit offset that no slot has. The search sets it while it listens. Unknown. */
enum { SEARCH_BIT_OFFSET = 1 << 14 };

enum {
    SEARCH_WINDOW = FRAME_WINDOW_SCAN | 16,
    PROBE_CONTROL = FRAME_ENABLE | PACKET_DH1,
    REPLY_CONTROL = FRAME_ENABLE | PACKET_DM1,
    REPLY_BYTES = 12,
};

/* What the peer sends once it has seen the reply. */
typedef struct {
    uint8_t lt_address, address[6];
    uint8_t reserved[6];
    uint8_t clock[4]; /* CLK27 to CLK2 start at bit 2 */
} SearchAnswer;

_Static_assert(sizeof(SearchAnswer) == 17 && offsetof(SearchAnswer, clock) == 13,
               "Vendor search answer");

static const uint8_t search_frequencies[] = {0, 0, 78};

static inline void search_offset(RadioFrame *frame, unsigned channel, unsigned target)
{
    if (channel < LAST_CHANNEL)
        radio_set_offset(frame, 0);
    else if (channel == LAST_CHANNEL)
        radio_set_offset(frame, (int32_t)(target - classic_clock()));
}

static void send_address(RadioFrame *frame)
{
    (void)frame_clock_offset(frame);
    int delta = (frame->rx_bit & FRAME_BIT_MASK) - PROBE_EDGE_US;
    uint8_t channel = random_page->channel;
    /* Crossing the slot boundary changes the phase. Read the clock
     * only after programming the corrected bit offset. */
    bool odd;
    if (delta >= 0) {
        frame->bit_offset = delta;
        odd = !(frame->rx_clock_low & 1);
    } else {
        frame->bit_offset = delta + BT_SLOT_US;
        odd = frame->rx_clock_low & 1;
    }
    radio_frame_select(frame, odd ? SLOTS_ODD : SLOTS_EVEN);
    search_offset(frame, channel, CLOCK_REPLY);
    random_page->found = SEARCH_REPLY;
    discovery_alarm(REPLY_START_SLOTS);
    /* The channel belongs to the incoming slot. Both TX banks belong
     * to the frame selected when the response alarm is armed. */
    frame = random_page->frame;
    frame->link_control[0] = REPLY_CONTROL;
    frame->link_control[1] = REPLY_CONTROL;
    frame->tx_header[0] = REPLY_BYTES << FRAME_LENGTH_SHIFT | ACL_CONTROL;
    frame->tx_header[1] = REPLY_BYTES << FRAME_LENGTH_SHIFT | ACL_CONTROL;
    memset(random_page->response, 0, sizeof random_page->response);
    memcpy(random_page->response, random_page->address, 6);
    discovery_alarm(REPLY_SLOTS);
}

void random_page_received(RadioFrame *frame, unsigned status)
{
    if (random_page->attempts == 0) {
        random_page->attempts = 1;
        send_address(frame);
    } else if (random_page->attempts == 1) {
        if (frame_flags(status) == FRAME_RX_GOOD) {
            random_page->found = SEARCH_ACCEPT;
            discovery_alarm(ACCEPT_SLOTS);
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
    frame->bit_offset = SEARCH_BIT_OFFSET;
    radio_frame_select(frame, SLOTS_ALL);
    if (channel < LAST_CHANNEL) {
        BT_CONTROL |= CONTROL_TEST_TRANSMIT;
        radio_set_offset(frame, 0);
    } else if (channel == LAST_CHANNEL) {
        BT_CONTROL &= ~CONTROL_TEST_TRANSMIT;
        radio_set_offset(frame, (int32_t)(CLOCK_LISTEN - classic_clock()));
    }
    BT_TEST_PATTERN &= ~PATTERN_SEARCH;
    BT_CONTROL |= CONTROL_SEARCH_LISTEN;
    BT_CONTROL |= CONTROL_UPDATE;
    discovery_alarm(LISTEN_SLOTS);
}

/* The size of the probe buffer goes out as the payload header, where 18 means two
 * bytes that start an L2CAP packet. Which of the two the hardware uses is unknown. */
enum { PROBE_HEADER = sizeof((struct RandomPage *)0)->response };

static void next_probe(struct RandomPage *request)
{
    request->found = SEARCH_PROBE;
    RadioFrame *frame = request->frame;
    radio_frame_select(frame, SLOTS_EVEN);
    BT_CONTROL |= CONTROL_TEST_TRANSMIT;
    BT_TEST_PATTERN |= PATTERN_SEARCH;
    random_page->attempts = 0;
    random_page->response[0] = random_page->remote.peer.parity[0];
    random_page->response[1] = random_page->remote.peer.parity[1];
    random_page->response[2] = random_page->remote.peer.parity[2];
    random_page->response[3] = random_page->remote.peer.parity[3];
    frame->link_control[0] = PROBE_CONTROL;
    frame->link_control[1] = PROBE_CONTROL;
    frame->tx_header[0] = PROBE_HEADER;
    frame->tx_header[1] = PROBE_HEADER;
    uint8_t next = random_page->channel + 1;
    if (next >= sizeof search_frequencies)
        next = 0;
    random_page->channel = next;
    unsigned channel = radio_search_channel(search_frequencies[next]);
    frame->rx_frequency = channel;
    frame->tx_frequency = channel;
    BT_CONTROL |= CONTROL_UPDATE;
    discovery_alarm(PROBE_SLOTS);
}

static void accept_response(struct RandomPage *request)
{
    RadioFrame *frame = request->frame;
    FhsInfo *remote = &request->remote;
    unsigned bank = frame->tx_toggle & 1;
    radio_frame_suspend(frame);
    discovery_cancel_alarm();
    const SearchAnswer *answer = (const SearchAnswer *)random_page->received;
    remote->lt_address = answer->lt_address;
    memcpy(remote->peer.address, answer->address, sizeof remote->peer.address);
    /* The owner sampled after the address copy supplies the clock and
     * relinquishes the frame. */
    struct RandomPage *owner = random_page;
    const uint8_t *clock = ((const SearchAnswer *)owner->received)->clock;
    uint32_t encoded =
        (((uint32_t)clock[3] << 24) & 0x1f000000) | clock[2] << 16 | clock[1] << 8 | clock[0];
    remote->peer.clock = encoded >> 2;
    remote->peer.clock_offset = remote->peer.clock - radio_rx_clock(frame);
    frame->window = BT_RX_WINDOW;
    unsigned bit = frame->rx_bit & FRAME_BIT_MASK;
    bool early = bit < SEARCH_EDGE_US;
    frame->bit_offset = (bit + (early ? BT_SLOT_US : 0) - SEARCH_EDGE_US) & FRAME_BIT_MASK;
    if (early)
        ++remote->peer.clock_offset;
    radio_access_parity(remote->peer.parity, remote->peer.address);
    radio_set_lt_address(frame, remote->lt_address);
    radio_set_offset(frame, (int32_t)remote->peer.clock_offset);
    radio_set_address(frame, remote->peer.address);
    radio_set_parity(frame, remote->peer.parity);
    radio_write_format(frame, FRAME_SLAVE);
    frame->link_control[bank] = FRAME_ENABLE | FRAME_CONTROL_BIT_4 | PACKET_NULL;
    frame->link_control[bank ^ 1] = FRAME_ENABLE | PACKET_NULL;
    frame->tx_header[bank] = FRAME_HEADER_EMPTY;
    owner->state = TURN_DONE;
    frame->rx_toggle = 0;
    discovery_enable_link(frame, false);
    owner->frame = NULL;
    radio_search_leave();
    BT_CONTROL |= CONTROL_UPDATE;
    /* Opening the link releases the request. The phase comes from the
     * same physical byte of the static TX pool after the handoff, even
     * when another allocation already occupies this slot. */
    const uint8_t *pool = (const uint8_t *)acl_tx_pool;
    size_t phase = (uintptr_t)&remote->peer.clock_offset_low - (uintptr_t)pool;
    radio_open_link(frame, remote, LINK_ROLE_SLAVE, (int16_t)frame->bit_offset);
    radio_frame_phase(frame, pool[phase] & 1 ? SLOTS_ODD : SLOTS_EVEN);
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
            search_offset(request->frame, request->channel, CLOCK_NEXT);
            random_page->found = SEARCH_LISTEN;
            discovery_alarm(LISTEN_SLOTS);
            break;
        case SEARCH_ACCEPT:
            accept_response(request);
            break;
        default:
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
        lmp_emit_event(HCI_EVENT_SEARCH_TIMEOUT, page_complete_fields, 4, 0,
                       (const uint8_t *)address, 1, 0);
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
    request->found = SEARCH_PROBE;
    request->clock_offset = classic_device.clock_base;
    radio_set_offset(frame, (int32_t)request->remote.peer.clock_offset);
    radio_set_address(frame, request->remote.peer.address);
    radio_set_parity(frame, request->remote.peer.parity);
    frame->mode = 0;
    frame->window = SEARCH_WINDOW;
    frame->bit_offset = SEARCH_BIT_OFFSET;
    radio_tx_pointer(frame, 0, request->response);
    radio_tx_pointer(frame, 1, random_page->response);
    radio_write_format(frame, FRAME_MASTER);
    frame->link_control[0] = PROBE_CONTROL;
    frame->link_control[1] = PROBE_CONTROL;
    frame->tx_header[0] = PROBE_HEADER;
    frame->tx_header[1] = PROBE_HEADER;
    frame->tx_control[0] &= ~FRAME_BANK_DONE;
    frame->tx_control[1] &= ~FRAME_BANK_DONE;
    request = random_page;
    request->channel = 0;
    BT_TEST_PATTERN &= ~PATTERN_ENABLE;
    BT_TEST_PATTERN |= PATTERN_SEARCH;
    BT_CONTROL |= CONTROL_TEST_TRANSMIT;
    BT_CONTROL |= CONTROL_FIXED_FREQUENCY;
    frame->rx_frequency = 0;
    frame->tx_frequency = 0;
    radio_scan_gain(frame, &request->agc);
    radio_frame_select(frame, SLOTS_ALL);
    random_page->state = TURN_ACTIVE;
    discovery_alarm(PROBE_SLOTS);
    return 0;
}

static unsigned search_pause(RadioActivity *activity)
{
    (void)activity;
    RadioFrame *frame = random_page->frame;
    if (frame) {
        random_page->state = TURN_PAUSED;
        radio_frame_suspend(frame);
        BT_CONTROL |= CONTROL_UPDATE;
        discovery_cancel_alarm();
    }
    return 0;
}

const ActivityOps search_ops = {search_start, search_pause};
