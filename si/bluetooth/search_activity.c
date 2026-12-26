#include "bluetooth/random_page.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/exchange.h"
#include "driver/br23.h"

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
