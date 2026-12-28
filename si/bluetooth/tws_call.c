#include "bluetooth/tws.h"
#include "bluetooth/classic_clock.h"
#include "system/timer.h"

enum { CALL_HISTORY = 8, MAX_DELAY = 0x41eb000, SLOT_US = 625 };

typedef struct {
    uint8_t sequence;
    uint32_t id;
    void *argument;
    uint32_t delay;
} CallRequest;

typedef struct {
    uint32_t id;
    TimerCallback callback;
} SyncCall;

_Static_assert(sizeof(CallRequest) == 16 && offsetof(CallRequest, id) == 4 &&
                   offsetof(CallRequest, delay) == 12 && sizeof(SyncCall) == 8,
               "TWS synchronous call");

extern const SyncCall tws_calls_begin[], tws_calls_end[];
static uint8_t tws_call_sequence;

#pragma code_seg(".text.classic_tws_code.call")

int tws_call_build(LmpConnection *link, uint8_t *output, int option)
{
    (void)link;
    (void)output;
    (void)option;
    return 0;
}

void tws_call_sent(LmpConnection *link)
{
    (void)link;
}

void tws_call_receive(LmpConnection *link, uint8_t *data, int length)
{
    (void)link;
    const CallRequest *request = (const CallRequest *)data;
    for (int pos = 0; pos < length; pos += sizeof *request, ++request) {
        if (request->sequence <= tws_call_sequence &&
            tws_call_sequence - request->sequence < CALL_HISTORY)
            continue;
        tws_call_sequence = request->sequence;
        int32_t slots = classic_clock_elapsed(0, request->delay);
        uint32_t id = request->id;
        for (const SyncCall *call = tws_calls_begin; call < tws_calls_end; ++call) {
            if (call->id != id)
                continue;
            if (call->callback) {
                int32_t us = (uint32_t)slots * SLOT_US;
                uint32_t ms = us / 1000;
                if (slots < 4 || slots > MAX_DELAY)
                    ms = 2;
                timer_high_once(request->argument, call->callback, ms);
                radio_native_clock();
                if (classic_bit_clock() <= 55)
                    radio_native_clock();
            }
            break;
        }
    }
}

int tws_call_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply)
{
    (void)reply;
    if (length)
        tws_call_receive(link, data, length);
    return 0;
}

void tws_call_event(LmpConnection *link, int event, void *context)
{
    (void)context;
    (void)link;
    if (event == TWS_RESET)
        tws_call_sequence = 0;
}

#pragma code_seg()

REGISTER_TWS_CHANNEL(tws_call_channel, 9) = {
    .id = 9,
    .group = 1,
    .build = tws_call_build,
    .sent = tws_call_sent,
    .exchange = tws_call_exchange,
    .acknowledged = tws_call_sent,
    .receive = tws_call_receive,
    .event = tws_call_event,
};
