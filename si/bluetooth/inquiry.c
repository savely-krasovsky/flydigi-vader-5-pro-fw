#include "bluetooth/inquiry.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"
#include <string.h>

static unsigned inquiry_resume(RadioActivity *activity)
{
    (void)activity;
    RadioFrame *frame = inquiry->frame;
    radio_scan_gain(frame, &inquiry->agc);
    radio_frame_select(frame, 0);
    inquiry->state = 2;
    discovery_alarm(18);
    return 0;
}

static unsigned inquiry_pause(RadioActivity *activity)
{
    (void)activity;
    radio_frame_suspend(inquiry->frame);
    inquiry->state = 3;
    discovery_cancel_alarm();
    return 0;
}

static const ActivityOps inquiry_ops = {inquiry_resume, inquiry_pause};

void radio_start_inquiry(const uint8_t *lap, int milliseconds, uint8_t limit)
{
    if (inquiry)
        return;
    RadioFrame *frame = radio_frame_alloc();
    if (!frame)
        return;
    inquiry = bt_malloc(sizeof *inquiry);
    if (!inquiry) {
        radio_frame_release(frame);
        return;
    }
    radio_frame_power(frame, radio_config.maximum.inquiry);
    memset(inquiry->history, 0, sizeof inquiry->history);
    inquiry->received = 0;
    uint8_t address[6] = {lap[0], lap[1], lap[2], 0, 0, 0};
    unsigned tx = frame->tx_toggle & 1;
    BT_INQUIRY_BUFFER = RADIO_DMA_OFFSET(inquiry->eir) | (1u << 31);
    frame->window = 70;
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(inquiry->fhs);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(inquiry->fhs);
    radio_rx_pointer(frame, 0, inquiry->fhs);
    radio_rx_pointer(frame, 1, inquiry->fhs);
    radio_set_offset(frame, 0);
    radio_set_address(frame, address);
    radio_set_parity(frame, general_inquiry_parity);
    radio_set_format(frame, inquiry->train, 8);
    frame->link_control[tx] = 0x4000;

    /* Finish this request even if a clock interrupt changes the active procedure. */
    struct Inquiry *request = inquiry;
    request->results.next = &request->results;
    request->results.previous = &request->results;
    request->substate = 0;
    request->timeout = classic_clock() + milliseconds * 1000 / BT_SLOT_US;
    request->complete = inquiry_complete;
    request->limit = limit;
    request->clock_offset = classic_device.clock_base;
    request->frame = frame;
    request->state = 1;
    request->activity.kind = RADIO_INQUIRY;
    request->activity.slots = 32;
    request->activity.quota = 1;
    request->activity.priority = 1;
    request->activity.ops = &inquiry_ops;
    request->activity.profile = 1;
    radio_idle_disable();
    activity_add(&inquiry->activity);
}
