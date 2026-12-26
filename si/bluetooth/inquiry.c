#include "bluetooth/inquiry.h"
#include "bluetooth/access_code.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/classic_device.h"
#include "bluetooth/classic_port.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp_scan.h"
#include "bluetooth/radio_config.h"
#include "bluetooth/radio_idle.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/radio_sleep.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"
#include "driver/crc.h"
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

enum { WAIT_FHS, WAIT_EIR, RESULT_READY };
enum { EIR_TYPES = 0xcc18, VALID_PACKET = 0x8f, INQUIRY_TRAIN = 4096 };

static void inquiry_check_limit(void)
{
    if (inquiry && classic_clock_ahead(classic_clock(), inquiry->timeout))
        inquiry->complete(NULL);
}

static void report_result(unsigned length)
{
    InquiryResult *result = &inquiry->result;
    uint16_t signature = crc16(result->remote.peer.address, sizeof result->remote.peer.address);
    for (unsigned i = 0; i < INQUIRY_HISTORY; ++i) {
        if (inquiry->result_crc[i] == signature)
            return;
    }

    /* The factory code increments the index before storing. Entry 30
     * shares the word holding the result count and response limit. */
    if (inquiry->received < INQUIRY_HISTORY) {
        unsigned index = ++inquiry->received;
        inquiry->result_crc[index] = signature;
    }
    if (inquiry->substate) {
        result->eir = bt_malloc(sizeof inquiry->eir);
        if (result->eir) {
            result->length = length;
            memcpy(result->eir, inquiry->eir, length);
        } else {
            result->length = 0;
        }
    }
    inquiry->substate = RESULT_READY;
    discovery_alarm(512);
    inquiry->complete(result);
    if (inquiry->limit && !--inquiry->limit)
        inquiry->complete(NULL);
    else
        inquiry_check_limit();
}

void inquiry_received(RadioFrame *frame, unsigned status, unsigned header)
{
    if ((status >> 8) != VALID_PACKET) {
        if (inquiry->substate != WAIT_EIR)
            return;
        inquiry->substate = RESULT_READY;
    }
    radio_gain(frame, true, 0);
    unsigned type = status & 15;
    unsigned length = (header >> 3) & 1023;
    if (inquiry->substate == WAIT_FHS && type == 2) {
        FhsInfo *info = discovery_read_fhs(&inquiry->result.remote, inquiry->fhs);
        info->peer.clock_offset = info->peer.clock - radio_rx_clock(frame);
        info->rssi = radio_rssi(BT_AGC->release);
        if (info->extended)
            inquiry->substate = WAIT_EIR;
        else
            BT_INQUIRY_BUFFER &= ~(1u << 31);
        discovery_alarm(8);
        if (!info->extended) {
            report_result(length);
            return;
        }
    } else if (inquiry->substate == WAIT_EIR) {
        BT_INQUIRY_BUFFER &= ~(1u << 31);
        inquiry->substate = RESULT_READY;
        if (EIR_TYPES & (1u << type)) {
            report_result(length);
            return;
        }
        discovery_alarm(8);
    } else if (inquiry->substate == WAIT_FHS) {
        inquiry->substate = RESULT_READY;
        discovery_alarm(8);
    }
    inquiry_check_limit();
}

void inquiry_timeout(void)
{
    uint32_t now = classic_clock();
    discovery_update_train(inquiry->frame, &inquiry->train, &inquiry->train_clock, now,
                           INQUIRY_TRAIN);
    inquiry->substate = WAIT_FHS;
    BT_INQUIRY_BUFFER |= 1u << 31;
    discovery_alarm(18);
    if (classic_clock_ahead(now, inquiry->timeout))
        inquiry->complete(NULL);
}
