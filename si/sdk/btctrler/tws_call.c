#include "sdk/btctrler/tws_call.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/radio_sleep.h"
#include "sdk/btctrler/tws.h"
#include "kernel/task_timer.h"
#include "kernel/timer.h"

/* A call less than this far behind the newest one is a repeat. */
enum { CALL_HISTORY = 8 };

/* A call due in less than MIN_DELAY_SLOTS, or in the past, runs after LATE_CALL_MS. */
enum { MIN_DELAY_SLOTS = 4, LATE_CALL_MS = 2, US_PER_MS = 1000 };

/* The position in a slot below which the clock is read a second time. */
enum { SLOT_START_US = 55 };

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

int tws_call_build(LmpConnection *link, void *output, int option)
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

void tws_call_receive(LmpConnection *link, void *data, int length)
{
    (void)link;
    const CallRequest *request = data;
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
                int32_t us = (int32_t)((uint32_t)slots * BT_SLOT_US);
                uint32_t ms = us / US_PER_MS;
                if (slots < MIN_DELAY_SLOTS || slots > CLASSIC_CLOCK_HORIZON)
                    ms = LATE_CALL_MS;
                timer_high_once(request->argument, call->callback, ms);
                radio_native_clock();
                if (classic_bit_clock() <= SLOT_START_US)
                    radio_native_clock();
            }
            break;
        }
    }
}

int tws_call_exchange(LmpConnection *link, void *data, int length, void *reply)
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

REGISTER_TWS_CHANNEL(tws_call_channel, 9) = {
    .id = TWS_CALL_CHANNEL,
    .group = 1,
    .build = tws_call_build,
    .sent = tws_call_sent,
    .exchange = tws_call_exchange,
    .acknowledged = tws_call_sent,
    .receive = tws_call_receive,
    .event = tws_call_event,
};
