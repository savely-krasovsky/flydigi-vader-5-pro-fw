#include "sdk/btctrler/inquiry.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/classic_device.h"
#include "sdk/btctrler/classic_port.h"
#include "sdk/btctrler/discovery_port.h"
#include "sdk/btctrler/handoff.h"
#include "sdk/btctrler/inquiry_event.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_config.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_idle.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/scan_start.h"
#include "sdk/btctrler/slots.h"
#include "driver/br23.h"
#include <string.h>

static unsigned inquiry_resume(RadioActivity *activity)
{
    (void)activity;
    RadioFrame *frame = inquiry->frame;
    radio_scan_gain(frame, &inquiry->agc);
    radio_frame_select(frame, SLOTS_EVEN);
    inquiry->state = TURN_ACTIVE;
    discovery_alarm(TRAIN_ALARM_SLOTS);
    return 0;
}

static unsigned inquiry_pause(RadioActivity *activity)
{
    (void)activity;
    radio_frame_suspend(inquiry->frame);
    inquiry->state = TURN_PAUSED;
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
    BT_INQUIRY_BUFFER = RADIO_DMA_OFFSET(inquiry->eir) | INQUIRY_BUFFER_ENABLE;
    frame->window = INQUIRY_WINDOW_US;
    frame->lmp_rx_pointer[0] = RADIO_DMA_OFFSET(inquiry->fhs);
    frame->lmp_rx_pointer[1] = RADIO_DMA_OFFSET(inquiry->fhs);
    radio_rx_pointer(frame, 0, inquiry->fhs);
    radio_rx_pointer(frame, 1, inquiry->fhs);
    radio_set_offset(frame, 0);
    radio_set_address(frame, address);
    radio_set_parity(frame, general_inquiry_parity);
    radio_set_format(frame, inquiry->train, FRAME_INQUIRY);
    frame->link_control[tx] = FRAME_ENABLE | PACKET_NULL;

    /* Finish this request even if a clock interrupt changes the active procedure. */
    struct Inquiry *request = inquiry;
    request->results.next = &request->results;
    request->results.previous = &request->results;
    request->substate = WAIT_FHS;
    request->timeout = classic_clock() + milliseconds * 1000 / BT_SLOT_US;
    request->complete = inquiry_complete;
    request->limit = limit;
    request->clock_offset = classic_device.clock_base;
    request->frame = frame;
    request->state = TURN_PENDING;
    activity_init(&request->activity, RADIO_INQUIRY, DISCOVERY_SLOTS, 1, &inquiry_ops);
    radio_idle_disable();
    activity_add(&inquiry->activity);
}
