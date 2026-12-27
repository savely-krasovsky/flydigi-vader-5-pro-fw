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
enum { EIR_TYPES = 0xcc18, VALID_PACKET = 0x8f, INQUIRY_TRAIN = 4096 };

static inline void inquiry_check_limit(void)
{
    struct Inquiry *request = inquiry;
    if (!request)
        return;
    uint32_t now = classic_clock();
    if (classic_clock_ahead(now, request->timeout))
        request->complete(NULL);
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
    bool report = false;
    if (inquiry->substate == WAIT_FHS && type == 2) {
        FhsInfo *info = discovery_read_fhs(&inquiry->result.remote, inquiry->fhs);
        info->peer.clock_offset = info->peer.clock - radio_rx_clock(frame);
        info->rssi = radio_rssi(BT_AGC->release);
        if (info->extended)
            inquiry->substate = WAIT_EIR;
        else
            BT_INQUIRY_BUFFER &= ~(1u << 31);
        discovery_alarm(8);
        report = !info->extended;
    } else if (inquiry->substate == WAIT_EIR) {
        BT_INQUIRY_BUFFER &= ~(1u << 31);
        inquiry->substate = RESULT_READY;
        report = EIR_TYPES & (1u << type);
        if (!report)
            discovery_alarm(8);
    } else if (inquiry->substate == WAIT_FHS) {
        inquiry->substate = RESULT_READY;
        discovery_alarm(8);
    }
    if (report)
        report_result(length);
    else
        inquiry_check_limit();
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
