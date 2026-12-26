#include "bluetooth/inquiry.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"
#include <string.h>

enum { RESULT_WITH_RSSI = 34, EXTENDED_RESULT = 47 };

static const char inquiry_fields[] = "1A11321";
static const char extended_inquiry_fields[] = "1A11321C048";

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

void radio_stop_inquiry(void)
{
    if (!inquiry)
        return;
    discovery_cancel_alarm();
    activity_remove(&inquiry->activity);
    radio_idle_enable();
    if (inquiry->result.eir) {
        bt_free(inquiry->result.eir);
        inquiry->result.eir = NULL;
    }
    radio_frame_release(inquiry->frame);
    bt_free(inquiry);
    inquiry = NULL;
}

void inquiry_cancel(void)
{
    radio_stop_inquiry();
}

int inquiry_complete(InquiryResult *result)
{
    if (!result) {
        lmp_inquiry_complete();
    } else if (result->eir) {
        lmp_emit_event(EXTENDED_RESULT, extended_inquiry_fields, 1, result->remote.peer.address, 0,
                       0, result->remote.peer.device_class, result->remote.peer.clock_offset,
                       result->remote.rssi, result->eir);
        bt_free(result->eir);
        result->eir = NULL;
    } else {
        /* The original short form supplies an extra reserved byte. */
        lmp_emit_event(RESULT_WITH_RSSI, inquiry_fields, 1, result->remote.peer.address, 0, 0, 0,
                       result->remote.peer.device_class, result->remote.peer.clock_offset,
                       result->remote.rssi);
    }
    return 0;
}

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
    memset(inquiry->result_crc, 0, sizeof inquiry->result_crc);
    inquiry->received = 0;
    uint8_t address[6] = {lap[0], lap[1], lap[2]};
    unsigned tx = frame->tx_toggle & 1;
    BT_INQUIRY_BUFFER = ((uintptr_t)inquiry->eir - BT_EXCHANGE_BASE) | (1u << 31);
    frame->window = 70;
    discovery_prepare_fhs(frame, inquiry->fhs);
    radio_set_offset(frame, 0);
    radio_set_address(frame, address);
    radio_set_parity(frame, general_inquiry_parity);
    radio_set_format(frame, inquiry->train, 8);
    frame->link_control[tx] = 0x4000;
    inquiry->results.next = inquiry->results.previous = &inquiry->results;
    inquiry->substate = 0;
    inquiry->timeout = classic_clock() + milliseconds * 1000 / BT_SLOT_US;
    inquiry->complete = inquiry_complete;
    inquiry->limit = limit;
    inquiry->clock_offset = classic_device.clock_base;
    inquiry->frame = frame;
    inquiry->state = 1;
    inquiry->activity.kind = RADIO_INQUIRY;
    inquiry->activity.slots = 32;
    inquiry->activity.quota = 1;
    inquiry->activity.priority = 1;
    inquiry->activity.ops = &inquiry_ops;
    inquiry->activity.profile = 1;
    radio_idle_disable();
    activity_add(&inquiry->activity);
}
