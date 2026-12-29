#include "sdk/btctrler/inquiry_rx.h"
#include "sdk/btctrler/discovery_irq.h"
#include "sdk/btctrler/discovery_port.h"
#include "sdk/btctrler/discovery_rx.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/inquiry.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_control.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_link.h"
#include "sdk/btctrler/slots.h"
#include "driver/br23.h"
#include "driver/crc.h"
#include <string.h>

/* An inquiry repeats one train for 2.56 s. */
enum { INQUIRY_TRAIN_SLOTS = 4096 };

/* The alarm that starts the next train after a response, and the pause that a
 * reported result gets. */
enum { NEXT_TRAIN_SLOTS = 8, REPORTED_SLOTS = 512 };

enum InquiryAction { AWAIT_PACKET, REPORT_PEER, RETRY_INQUIRY, MISSED_EIR };

static inline void inquiry_check_limit(struct Inquiry *request)
{
    if (!request)
        return;
    uint32_t now = classic_clock();
    if (classic_clock_ahead(now, request->timeout))
        request->complete(NULL);
}

static bool report_result(InquiryResult *result, uint16_t length)
{
    uint16_t signature = crc16(result->remote.peer.address, sizeof result->remote.peer.address);
    for (unsigned i = 0; i < INQUIRY_HISTORY; ++i) {
        if (signature == inquiry->result_crc[i])
            return false;
    }

    /* The index is incremented before storing. Entry 30 shares the word
     * holding the result count and response limit. */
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
    discovery_alarm(REPORTED_SLOTS);
    inquiry->complete(result);
    return true;
}

static enum InquiryAction receive_fhs(RadioFrame *frame, struct Inquiry *request, FhsInfo *info,
                                      unsigned type)
{
    if (type != PACKET_FHS)
        return RETRY_INQUIRY;
    enum InquiryAction action = AWAIT_PACKET;
    discovery_read_fhs(info, request->fhs);
    info->peer.clock_offset = info->peer.clock - radio_rx_clock(frame);
    info->rssi = radio_rssi(BT_AGC->release);
    if (info->extended) {
        /* To WAIT_EIR, unless an alarm has moved the request on meanwhile. */
        ++request->substate;
    } else {
        BT_INQUIRY_BUFFER &= ~INQUIRY_BUFFER_ENABLE;
        action = REPORT_PEER;
    }
    discovery_alarm(NEXT_TRAIN_SLOTS);
    return action;
}

static enum InquiryAction receive_extended(struct Inquiry *request, unsigned type)
{
    enum InquiryAction action = RETRY_INQUIRY;
    switch (type) {
        case PACKET_DM1:
        case PACKET_DH1:
        case PACKET_DM3:
        case PACKET_DH3:
        case PACKET_DM5:
        case PACKET_DH5:
            request->substate = RESULT_READY;
            action = REPORT_PEER;
            break;
        default:
            break;
    }
    BT_INQUIRY_BUFFER &= ~INQUIRY_BUFFER_ENABLE;
    return action;
}

void inquiry_received(RadioFrame *frame, unsigned status, unsigned header)
{
    /* The result belongs to the frame being received. An alarm can
     * replace the request that supplies the history and callback. */
    InquiryResult *result = &inquiry->result;
    enum InquiryAction action = AWAIT_PACKET;
    if (frame_flags(status) != FRAME_RX_GOOD) {
        if (inquiry->substate != WAIT_EIR)
            return;
        inquiry->substate = RESULT_READY;
        action = MISSED_EIR;
    }
    radio_gain(frame, true, 0);
    unsigned type = frame_packet_type(status);
    uint16_t length = frame_payload_length(header);
    struct Inquiry *request = inquiry;
    if (request->substate == WAIT_FHS)
        action = receive_fhs(frame, request, &result->remote, type);
    else if (request->substate == WAIT_EIR)
        action = receive_extended(request, type);
    switch (action) {
        case AWAIT_PACKET:
        case MISSED_EIR:
            break;
        case REPORT_PEER:
            if (!report_result(result, length))
                return;
            break;
        case RETRY_INQUIRY:
            /* An alarm may have made another request the current one. The factory
             * changes this one as well. */
            request->substate = RESULT_READY;
            discovery_alarm(NEXT_TRAIN_SLOTS);
            break;
    }
    /* The result callback can change ownership. The remaining count and
     * the subsequent deadline check use the same request. */
    request = inquiry;
    if (action == REPORT_PEER && request->limit && !--request->limit) {
        request->complete(NULL);
        return;
    }
    inquiry_check_limit(request);
}

void inquiry_timeout(void)
{
    /* The train belongs to the frame selected before the clock latch.
     * The alarm can hand over to a different inquiry before expiry. */
    struct Inquiry *request = inquiry;
    RadioFrame *frame = request->frame;
    uint32_t now = classic_clock();
    discovery_update_train(frame, &request->train, &request->train_clock, now, INQUIRY_TRAIN_SLOTS);
    request->substate = WAIT_FHS;
    BT_INQUIRY_BUFFER |= INQUIRY_BUFFER_ENABLE;
    discovery_alarm(TRAIN_ALARM_SLOTS);
    request = inquiry;
    if (classic_clock_ahead(now, request->timeout))
        request->complete(NULL);
}
