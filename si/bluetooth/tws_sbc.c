#include "bluetooth/tws_sbc.h"
#include "bluetooth/tws.h"
#include <string.h>

SbcMessage sbc_messages[2];
static uint8_t sbc_bank;
static uint8_t sbc_state;

static int tws_sbc_build(LmpConnection *link, uint8_t *output, int option)
{
    (void)link;
    (void)option;
    SbcMessage *message = &sbc_messages[sbc_bank];
    if (!message->pending)
        return 0;
    output[0] = message->command;
    output[1] = message->flag;
    output[2] = 0;
    output[3] = 0;
    memcpy(output + 4, message->data, message->length);
    sbc_messages[sbc_bank].sent = 1;
    return sbc_messages[sbc_bank].length + 4;
}

static void tws_sbc_sent(LmpConnection *link)
{
    (void)link;
    SbcMessage *message = &sbc_messages[sbc_bank];
    if (message->sent) {
        message->pending = message->sent = 0;
        if (++sbc_bank >= 2)
            sbc_bank = 0;
    }
}

static void tws_sbc_receive(LmpConnection *link, uint8_t *data, int length)
{
    (void)link;
    (void)length;
    if (!data[0])
        sbc_state = data[4];
}

static int tws_sbc_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply)
{
    if (length)
        tws_sbc_receive(link, data, length);
    return reply ? tws_sbc_build(link, reply, 0) : 0;
}

static void tws_sbc_event(LmpConnection *link, int event, void *context)
{
    (void)context;
    (void)link;
    if (event >= 36 && event <= 37 && sbc_state)
        sbc_state = 0;
}

REGISTER_TWS_CHANNEL(tws_sbc_channel, 7) = {
    .id = TWS_SBC_CHANNEL,
    .group = 1,
    .build = tws_sbc_build,
    .sent = tws_sbc_sent,
    .exchange = tws_sbc_exchange,
    .acknowledged = tws_sbc_sent,
    .receive = tws_sbc_receive,
    .event = tws_sbc_event,
};
