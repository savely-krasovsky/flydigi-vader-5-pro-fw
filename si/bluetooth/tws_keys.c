#include "bluetooth/tws.h"
#include "reconstruction/ram.h"
#include "system/event.h"
#include "system/interrupt.h"
#include <string.h>

enum { KEY_BANK = 1, KEY_SENT = 2, KEY_RECORD_SIZE = 8 };

int tws_keys_build(LmpConnection *link, uint8_t *output, int option)
{
    (void)link;
    (void)option;
    interrupt_lock();
    unsigned bank = controller.tws_key_bank & KEY_BANK;
    if (controller.tws_key_length[bank]) {
        controller.tws_key_bank |= KEY_SENT;
        *output++ = controller.tws_key_tx;
        memcpy(output, controller.tws_keys[bank], controller.tws_key_length[bank]);
    }
    interrupt_unlock();
    unsigned length = controller.tws_key_length[bank];
    return length ? length + 1 : 0;
}

void tws_keys_sent(LmpConnection *link)
{
    (void)link;
    interrupt_lock();
    if (controller.tws_key_bank & KEY_SENT) {
        unsigned bank = controller.tws_key_bank & KEY_BANK;
        controller.tws_key_length[bank] = 0;
        controller.tws_key_bank = bank ^ KEY_BANK;
        ++controller.tws_key_tx;
    }
    interrupt_unlock();
}

void tws_keys_receive(LmpConnection *link, uint8_t *data, int length)
{
    (void)link;
    SystemEvent event = {.type = 0};
    uint8_t sequence = *data++;
    if (sequence == controller.tws_key_rx)
        return;
    controller.tws_key_rx = sequence;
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

int tws_keys_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply)
{
    if (length)
        tws_keys_receive(link, data, length);
    return reply ? tws_keys_build(link, reply, 0) : 0;
}

void tws_keys_event(LmpConnection *link, int event, void *context)
{
    (void)context;
    (void)link;
    if (event == TWS_RESET) {
        controller.tws_key_rx = 0;
        controller.tws_key_tx = 1;
        controller.tws_key_bank = 0;
        controller.tws_key_length[0] = 0;
        controller.tws_key_length[1] = 0;
    }
}
