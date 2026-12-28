#include "bluetooth/tws.h"
#include "system/interrupt.h"
#include "system/message.h"
#include <string.h>

enum { MEDIA_SENT = 51, MEDIA_LAST, MEDIA_ACK, MEDIA_REQUEST = 2, WINDOW = 3 };

typedef struct {
    uint16_t length;
    uint8_t channel, reserved, sequence, last, sent, acknowledged;
    uint8_t data[];
} MediaFrame;

_Static_assert(sizeof(MediaFrame) == 8 && offsetof(MediaFrame, sequence) == 4 &&
                   offsetof(MediaFrame, data) == 8,
               "Local media frame");

static ListHead tws_media_queue = {&tws_media_queue, &tws_media_queue};
static const char tws_name[] = "tws";

void tws_list_join(ListHead *next, ListHead *previous)
{
    list_connect(next, previous);
}

void tws_list_append(ListHead *entry, ListHead *head)
{
    list_insert_tail(entry, head);
}

/* BR23 keeps the media callbacks in tws_media_sync_code. The common
 * list operations above also serve the controller's data channel. */
#pragma code_seg(".text.tws_media_sync_code")
static int tws_media_build(LmpConnection *link, uint8_t *output, int option)
{
    (void)link;
    (void)output;
    (void)option;
    return 0;
}

static void tws_media_sent(LmpConnection *link)
{
    (void)link;
}

static inline MediaFrame *pending(ListHead *node)
{
    return (MediaFrame *)((ReceivePacket *)node)->data;
}

static int tws_media_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply)
{
    (void)link;
    (void)data;
    (void)length;
    if (reply) {
        reply[0] = 0;
        reply[1] = 0;
    }
    for (ListHead *node = tws_media_queue.next, *next; node != &tws_media_queue; node = next) {
        next = node->next;
        MediaFrame *frame = pending(node);
        if (!frame->acknowledged)
            frame->acknowledged = 1;
    }
    return 2;
}

static void tws_media_receive(LmpConnection *link, uint8_t *data, int length)
{
    (void)link;
    (void)length;
    int in_flight = 0;
    for (ListHead *node = tws_media_queue.next, *next; node != &tws_media_queue; node = next) {
        next = node->next;
        MediaFrame *frame = pending(node);
        if (frame->acknowledged)
            continue;
        if (frame->sent) {
            ++in_flight;
            continue;
        }
        if (in_flight >= WINDOW || tws_tx_space() < WINDOW * (frame->length + 32u))
            break;
        TransmitPacket *packet = tws_tx_alloc(frame->length + sizeof *frame);
        if (!packet)
            break;
        frame->sent = 1;
        MediaFrame *out = (MediaFrame *)packet->data;
        out->channel = TWS_MEDIA_CHANNEL;
        out->sequence = frame->sequence;
        memcpy(out->data, frame->data, frame->length);
        bool last = next == &tws_media_queue;
        packet->event_after = last ? MEDIA_LAST : MEDIA_SENT;
        out->last = last;
        unsigned payload = frame->length;
        packet->length = payload + sizeof *out;
        out->length = payload + 4;
        /* The gamepad build supplies no TWS radio link. */
        radio_enqueue(NULL, packet);
        if (++in_flight)
            tws_request(MEDIA_REQUEST);
    }
    if (*data)
        tws_request(MEDIA_REQUEST);
}

static void tws_media_event(LmpConnection *link, int event, void *context)
{
    (void)link;
    switch (event) {
        case MEDIA_SENT:
        case MEDIA_LAST: {
            TransmitPacket *packet = *(TransmitPacket **)context;
            tws_media_exchange(NULL, packet->data + 4, 1, NULL);
            task_post(tws_name, MEDIA_ACK, 0, NULL);
            break;
        }
        case MEDIA_ACK:
            interrupt_lock();
            tws_media_exchange(NULL, NULL, 0, NULL);
            interrupt_unlock();
            break;
    }
}

#pragma code_seg()

/* Local media shares the sync-call slot but uses its own wire ID. */
REGISTER_TWS_CHANNEL(tws_media_channel, 9) = {
    .id = TWS_MEDIA_CHANNEL,
    .group = 1,
    .build = tws_media_build,
    .sent = tws_media_sent,
    .exchange = tws_media_exchange,
    .acknowledged = tws_media_sent,
    .receive = tws_media_receive,
    .event = tws_media_event,
};
