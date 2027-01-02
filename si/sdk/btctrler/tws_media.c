#include "btctrler/tws_media.h"
#include "btctrler/tws.h"
#include "btctrler/tws_transmit.h"
#include "kernel/interrupt.h"
#include "system/os/os_api.h"
#include <string.h>

/* The task number for tws_request(), and the frames that may wait for an answer. */
enum { MEDIA_REQUEST = 2, WINDOW_FRAMES = 3 };

/* The exchange returns two zero bytes. */
enum { REPLY_BYTES = 2 };

/* What a frame takes from the pool besides its payload. */
enum { FRAME_OVERHEAD_BYTES = 32 };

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

static int tws_media_build(LmpConnection *link, void *output, int option)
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

static int tws_media_exchange(LmpConnection *link, void *data, int length, void *reply)
{
    (void)link;
    (void)data;
    (void)length;
    if (reply)
        memset(reply, 0, REPLY_BYTES);
    for (ListHead *node = tws_media_queue.next, *next; node != &tws_media_queue; node = next) {
        next = node->next;
        MediaFrame *frame = pending(node);
        if (!frame->acknowledged)
            frame->acknowledged = 1;
    }
    return REPLY_BYTES;
}

static void tws_media_receive(LmpConnection *link, void *data, int length)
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
        if (in_flight >= WINDOW_FRAMES ||
            tws_tx_space() < WINDOW_FRAMES * (unsigned)(frame->length + FRAME_OVERHEAD_BYTES))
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
        packet->event_after = last ? TWS_MEDIA_LAST : TWS_MEDIA_SENT;
        out->last = last;
        unsigned payload = frame->length;
        packet->length = payload + sizeof *out;
        out->length = payload + sizeof *out - offsetof(MediaFrame, sequence);
        /* The gamepad build supplies no TWS radio link. */
        radio_enqueue(NULL, packet);
        if (++in_flight)
            tws_request(MEDIA_REQUEST);
    }
    if (*(const uint8_t *)data)
        tws_request(MEDIA_REQUEST);
}

static void tws_media_event(LmpConnection *link, int event, void *context)
{
    (void)link;
    switch (event) {
        case TWS_MEDIA_SENT:
        case TWS_MEDIA_LAST: {
            TransmitPacket *packet = *(TransmitPacket **)context;
            tws_media_exchange(NULL, packet->data + offsetof(MediaFrame, sequence), 1, NULL);
            os_taskq_post_type(tws_name, TWS_MEDIA_ACK, 0, NULL);
            break;
        }
        case TWS_MEDIA_ACK:
            local_irq_disable();
            tws_media_exchange(NULL, NULL, 0, NULL);
            local_irq_enable();
            break;
        default:
            break;
    }
}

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
