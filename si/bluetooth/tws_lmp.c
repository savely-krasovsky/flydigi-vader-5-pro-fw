#include "bluetooth/tws.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/slot_timer.h"
#include "reconstruction/ram.h"
#include <string.h>

enum {
    LMP_SNAPSHOT = offsetof(LmpConnection, handle) - offsetof(LmpConnection, stage),
    TWS_INITIATOR = 1,
};

_Static_assert(LMP_SNAPSHOT == 48 && offsetof(LmpConnection, esco_state) == 77,
               "TWS link manager snapshot");

static void tws_timeout(void *context);

int tws_lmp_build(LmpConnection *link, uint8_t *output, int option)
{
    (void)option;
    if (controller.tws_role & TWS_INITIATOR) {
        if (!controller.tws_delay) {
            unsigned interval = controller.tws_interval;
            unsigned delay = 3 * interval + interval / 2;
            controller.tws_delay = delay;
            uint8_t timer = slot_timer_allocate();
            slot_timer_set(timer, tws_timeout, (void *)(uintptr_t)timer, delay);
        }
        *(uint32_t *)output = controller.tws_delay;
        return sizeof controller.tws_delay;
    }
    if (!controller.tws_lmp_pending)
        return 0;
    memcpy(output, &link->stage, LMP_SNAPSHOT);
    return LMP_SNAPSHOT;
}

void tws_lmp_sent(LmpConnection *link)
{
    (void)link;
    controller.tws_lmp_pending = 0;
}

int tws_lmp_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply)
{
    (void)reply;
    if (length == sizeof controller.tws_delay) {
        if (!controller.tws_delay) {
            controller.tws_delay = *(uint32_t *)data;
            int32_t delay = classic_clock_elapsed(0, *(uint32_t *)data);
            uint8_t timer = slot_timer_allocate();
            slot_timer_set(timer, tws_timeout, (void *)(uintptr_t)timer, delay > 2 ? delay : 2);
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
    LmpConnection *link = controller.tws_connection;
    slot_timer_release((uintptr_t)context);
    slot_timer_disable(controller.tws_timer);
    if (controller.tws_role & TWS_INITIATOR) {
        semaphore_post(controller.tws_ready);
    } else if (link && link->link) {
        controller_post_link(link->link, 2, LINK_DETACH, controller.tws_reason);
        lmp_discard_audio(link);
    }
    ListHead *head = &controller.tws_pending;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        next = entry->next;
        list_connect(next, entry->previous);
        receive_release((ReceivePacket *)entry);
    }
    controller.tws_state = 0;
    controller.tws_role = 0;
    controller.tws_delay = 0;
}

/* This profile leaves the AFH callbacks registered but inactive. */
int tws_afh_build(LmpConnection *link, uint8_t *output, int option)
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

int tws_afh_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply)
{
    (void)link;
    (void)data;
    (void)length;
    (void)reply;
    return 0;
}

void tws_afh_receive(LmpConnection *link, uint8_t *data, int length)
{
    (void)link;
    (void)data;
    (void)length;
}

REGISTER_TWS_CHANNEL(tws_lmp_channel, 2) = {
    .id = 2,
    .group = 2,
    .build = tws_lmp_build,
    .sent = tws_lmp_sent,
    .exchange = tws_lmp_exchange,
};

REGISTER_TWS_CHANNEL(tws_afh_channel, 3) = {
    .id = 3,
    .group = 2,
    .build = tws_afh_build,
    .sent = tws_afh_sent,
    .exchange = tws_afh_exchange,
    .receive = tws_afh_receive,
};
