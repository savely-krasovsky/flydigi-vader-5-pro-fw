#include "sdk/btctrler/tws_sbc.h"
#include "sdk/btctrler/tws.h"
#include <string.h>

SbcMessage sbc_messages[2];
static uint8_t sbc_bank;
static uint8_t sbc_state;

/* What precedes the data on the wire. */
typedef struct {
    uint8_t command, flag, reserved[2];
} SbcHeader;

_Static_assert(sizeof(SbcHeader) == 4 && offsetof(SbcHeader, flag) == 1, "SBC header");

static int tws_sbc_build(LmpConnection *link, void *output, int option)
{
    (void)link;
    (void)option;
    SbcMessage *message = &sbc_messages[sbc_bank];
    if (!message->pending)
        return 0;
    SbcHeader *header = output;
    *header = (SbcHeader){.command = message->command, .flag = message->flag};
    memcpy(header + 1, message->data, message->length);
    sbc_messages[sbc_bank].sent = 1;
    return (int)(sbc_messages[sbc_bank].length + sizeof *header);
}

static void tws_sbc_sent(LmpConnection *link)
{
    (void)link;
    SbcMessage *message = &sbc_messages[sbc_bank];
    if (message->sent) {
        message->pending = message->sent = 0;
        if (++sbc_bank >= sizeof sbc_messages / sizeof sbc_messages[0])
            sbc_bank = 0;
    }
}

static void tws_sbc_receive(LmpConnection *link, void *data, int length)
{
    (void)link;
    (void)length;
    const SbcHeader *header = data;
    if (!header->command)
        sbc_state = *(const uint8_t *)(header + 1);
}

static int tws_sbc_exchange(LmpConnection *link, void *data, int length, void *reply)
{
    if (length)
        tws_sbc_receive(link, data, length);
    return reply ? tws_sbc_build(link, reply, 0) : 0;
}

static void tws_sbc_event(LmpConnection *link, int event, void *context)
{
    (void)context;
    (void)link;
    if ((event == TWS_EVENT_36 || event == TWS_EVENT_37) && sbc_state)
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
