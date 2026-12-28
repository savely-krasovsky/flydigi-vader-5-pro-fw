#pragma code_seg(".text.classic_rf_code.receive")

#include "bluetooth/inquiry.h"
#include "bluetooth/access_code.h"
#include "bluetooth/discovery_irq.h"
#include "bluetooth/exchange.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/transport.h"
#include "driver/br23.h"
#include "driver/crc.h"
#include <string.h>

enum { WAIT_FHS, WAIT_EIR, RESULT_READY };
enum { VALID_PACKET = 0x8f, INQUIRY_TRAIN = 4096 };
enum { FHS = 2, DM1 = 3, DH1 = 4, DM3 = 10, DH3 = 11, DM5 = 14, DH5 = 15 };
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
        if (inquiry->result_crc[i] == signature)
            return false;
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
    return true;
}

void inquiry_received(RadioFrame *frame, unsigned status, unsigned header)
{
    /* The result belongs to the frame being received. An alarm can
     * replace the request that supplies the history and callback. */
    InquiryResult *result = &inquiry->result;
    enum InquiryAction action = AWAIT_PACKET;
    unsigned flags = status >> 8;
    /* Compare the high byte independently of the packet type. */
    __asm__("" : "+r"(flags));
    if (flags != VALID_PACKET) {
        if (inquiry->substate != WAIT_EIR)
            return;
        inquiry->substate = RESULT_READY;
        action = MISSED_EIR;
    }
    radio_gain(frame, true, 0);
    unsigned type = status & 15;
    uint16_t length = (header >> 3) & 1023;
    struct Inquiry *request = inquiry;
    switch (request->substate) {
        case WAIT_FHS: {
            if (type != FHS) {
                action = RETRY_INQUIRY;
                break;
            }
            /* The FHS owner stays fixed through the AGC sample. */
            FhsInfo *info = &result->remote;
            discovery_read_fhs(info, request->fhs);
            info->peer.clock_offset = info->peer.clock - radio_rx_clock(frame);
            info->rssi = radio_rssi(BT_AGC->release);
            if (info->extended)
                ++request->substate;
            else {
                BT_INQUIRY_BUFFER &= ~(1u << 31);
                action = REPORT_PEER;
            }
            discovery_alarm(8);
            break;
        }
        case WAIT_EIR:
            /* Release a supported EIR after marking the result ready.
             * For other packet types, release first and then retry. */
            switch (type) {
                case DM1:
                case DH1:
                case DM3:
                case DH3:
                case DM5:
                case DH5:
                    request->substate = RESULT_READY;
                    BT_INQUIRY_BUFFER &= ~(1u << 31);
                    action = REPORT_PEER;
                    break;
                default:
                    BT_INQUIRY_BUFFER &= ~(1u << 31);
                    action = RETRY_INQUIRY;
                    break;
            }
            break;
    }
    switch (action) {
        case AWAIT_PACKET:
        case MISSED_EIR:
            break;
        case REPORT_PEER:
            if (!report_result(result, length))
                return;
            break;
        case RETRY_INQUIRY:
            inquiry->substate = RESULT_READY;
            discovery_alarm(8);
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
    discovery_update_train(frame, &request->train, &request->train_clock, now, INQUIRY_TRAIN);
    request->substate = WAIT_FHS;
    BT_INQUIRY_BUFFER |= 1u << 31;
    discovery_alarm(18);
    request = inquiry;
    if (classic_clock_ahead(now, request->timeout))
        request->complete(NULL);
}
