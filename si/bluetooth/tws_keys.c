#include "base/state.h"
#include "bluetooth/tws.h"
#include "kernel/interrupt.h"
#include "system/event_hooks.h"
#include <string.h>

MODULE_STATE struct {
    uint8_t rx;
    uint8_t tx;
    uint8_t bank;
    uint8_t length[2];
    uint8_t keys[2][16];
} tws_key_queue;

enum { TWS_KEYS_CHANNEL = 8, KEY_BANK = 1, KEY_SENT = 2, KEY_RECORD_SIZE = 8 };

static int tws_keys_build(LmpConnection *link, uint8_t *output, int option)
{
    (void)link;
    (void)option;
    interrupt_lock();
    unsigned bank = tws_key_queue.bank & KEY_BANK;
    unsigned count = tws_key_queue.length[bank];
    if (count) {
        tws_key_queue.bank |= KEY_SENT;
        *output++ = tws_key_queue.tx;
        memcpy(output, tws_key_queue.keys[bank], count);
    }
    interrupt_unlock();

    /* A completion can switch banks as soon as interrupts resume. The
     * result samples the original bank's live byte, even if it changed
     * after the copy. */
    const volatile uint8_t *slot = &tws_key_queue.length[bank];
    unsigned length = *slot;
    if (length)
        return length + 1;
    return 0;
}

static void tws_keys_sent(LmpConnection *link)
{
    (void)link;
    interrupt_lock();
    if (tws_key_queue.bank & KEY_SENT) {
        unsigned bank = tws_key_queue.bank & KEY_BANK;
        tws_key_queue.length[bank] = 0;
        tws_key_queue.bank = bank ^ KEY_BANK;
        ++tws_key_queue.tx;
    }
    interrupt_unlock();
}

static void tws_keys_receive(LmpConnection *link, uint8_t *data, int length)
{
    (void)link;
    SystemEvent event = {.type = 0};
    uint8_t sequence = *data++;
    if (sequence == tws_key_queue.rx)
        return;
    tws_key_queue.rx = sequence;
    event.source = SOURCE_TWS;
    event.type = EVENT_KEY;
    /* The count uses the eight-byte record size, but the controller
     * advances its input cursor by only the action and value bytes. */
    for (int consumed = 1; consumed < length; consumed += KEY_RECORD_SIZE) {
        event.key.action = data[0];
        event.key.value = data[1];
        data += 2;
        event_post(&event);
    }
}

static int tws_keys_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply)
{
    if (length)
        tws_keys_receive(link, data, length);
    return reply ? tws_keys_build(link, reply, 0) : 0;
}

static void tws_keys_event(LmpConnection *link, int event, void *context)
{
    (void)context;
    (void)link;
    if (event == TWS_RESET) {
        tws_key_queue.rx = 0;
        tws_key_queue.tx = 1;
        tws_key_queue.bank = 0;
        tws_key_queue.length[0] = 0;
        tws_key_queue.length[1] = 0;
    }
}

/* This board installs one static handler. It leaves key events available
 * to the listeners registered by tasks. */
static void key_event(SystemEvent *event)
{
    (void)event;
}

SYS_EVENT_HANDLER(EVENT_KEY, key_event, 4);

REGISTER_TWS_CHANNEL(tws_keys_channel, 8) = {
    .id = TWS_KEYS_CHANNEL,
    .group = 1,
    .build = tws_keys_build,
    .sent = tws_keys_sent,
    .exchange = tws_keys_exchange,
    .acknowledged = tws_keys_sent,
    .receive = tws_keys_receive,
    .event = tws_keys_event,
};
