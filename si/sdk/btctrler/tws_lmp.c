#include "sdk/btctrler/tws_lmp.h"
#include "base/state.h"
#include "sdk/btctrler/audio_queue.h"
#include "sdk/btctrler/classic_clock.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/slot_timer.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/tws.h"
#include "sdk/btctrler/tws_stream.h"
#include <string.h>

MODULE_STATE struct {
    uint8_t role;
    uint8_t reason;
    uint8_t pending;
    uint8_t interval;
    uint8_t timer;
    uint32_t delay;
    Semaphore *ready;
} tws_sync;

enum {
    LMP_SNAPSHOT = offsetof(LmpConnection, handle) - offsetof(LmpConnection, stage),
    /* tws_sync.role */
    TWS_INITIATOR = 1,
    /* The shortest wait before both sides leave the link, in slots. */
    MIN_DELAY_SLOTS = 2,
};

_Static_assert(LMP_SNAPSHOT == 48 && offsetof(LmpConnection, esco_state) == 77,
               "TWS link manager snapshot");

static void tws_timeout(void *context);

int tws_lmp_build(LmpConnection *link, void *output, int option)
{
    (void)option;
    if (tws_sync.role & TWS_INITIATOR) {
        if (!tws_sync.delay) {
            unsigned interval = tws_sync.interval;
            unsigned delay = 3 * interval + interval / 2;
            tws_sync.delay = delay;
            uint8_t timer = slot_timer_allocate();
            slot_timer_set(timer, tws_timeout, (void *)(uintptr_t)timer, delay);
        }
        *(uint32_t *)output = tws_sync.delay;
        return sizeof tws_sync.delay;
    }
    if (!tws_sync.pending)
        return 0;
    memcpy(output, &link->stage, LMP_SNAPSHOT);
    return LMP_SNAPSHOT;
}

void tws_lmp_sent(LmpConnection *link)
{
    (void)link;
    tws_sync.pending = 0;
}

int tws_lmp_exchange(LmpConnection *link, void *data, int length, void *reply)
{
    (void)reply;
    if (length == sizeof tws_sync.delay) {
        if (!tws_sync.delay) {
            tws_sync.delay = *(uint32_t *)data;
            int32_t delay = classic_clock_elapsed(0, *(uint32_t *)data);
            uint8_t timer = slot_timer_allocate();
            slot_timer_set(timer, tws_timeout, (void *)(uintptr_t)timer,
                           delay > MIN_DELAY_SLOTS ? delay : MIN_DELAY_SLOTS);
        }
    } else {
        uint8_t esco = link->esco_state;
        memcpy(&link->stage, data, LMP_SNAPSHOT);
        if (esco)
            link->esco_state = esco;
    }
    return 0;
}

static void tws_timeout(void *context)
{
    LmpConnection *link = tws_stream.connection;
    slot_timer_release((uintptr_t)context);
    slot_timer_disable(tws_sync.timer);
    if (tws_sync.role & TWS_INITIATOR) {
        semaphore_post(tws_sync.ready);
    } else if (link && link->link) {
        controller_post_link(link->link, 2, LINK_DETACH, tws_sync.reason);
        lmp_discard_audio(link);
    }
    ListHead *head = &tws_stream.pending;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        next = entry->next;
        list_connect(next, entry->previous);
        receive_release((ReceivePacket *)entry);
    }
    tws_stream.state = 0;
    tws_sync.role = 0;
    tws_sync.delay = 0;
}

/* The AFH channel is registered but does nothing here. */
int tws_afh_build(LmpConnection *link, void *output, int option)
{
    (void)link;
    (void)output;
    (void)option;
    return 0;
}

void tws_afh_sent(LmpConnection *link)
{
    (void)link;
}

int tws_afh_exchange(LmpConnection *link, void *data, int length, void *reply)
{
    (void)link;
    (void)data;
    (void)length;
    (void)reply;
    return 0;
}

void tws_afh_receive(LmpConnection *link, void *data, int length)
{
    (void)link;
    (void)data;
    (void)length;
}

REGISTER_TWS_CHANNEL(tws_lmp_channel, 2) = {
    .id = TWS_LMP_CHANNEL,
    .group = 2,
    .build = tws_lmp_build,
    .sent = tws_lmp_sent,
    .exchange = tws_lmp_exchange,
};

REGISTER_TWS_CHANNEL(tws_afh_channel, 3) = {
    .id = TWS_AFH_CHANNEL,
    .group = 2,
    .build = tws_afh_build,
    .sent = tws_afh_sent,
    .exchange = tws_afh_exchange,
    .receive = tws_afh_receive,
};
