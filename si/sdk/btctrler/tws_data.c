#include "sdk/btctrler/tws_data.h"
#include "sdk/btctrler/audio_queue.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/slot_timer.h"
#include "sdk/btctrler/tws_media.h"
#include "sdk/btctrler/tws_stream.h"
#include "sdk/btctrler/tws_transfer.h"
#include "sdk/btctrler/tws_transmit.h"
#include "kernel/interrupt.h"
#include <string.h>

TwsStream tws_stream;

/* TwsAudioFlow.recovery. After MAX_STALLS polls without room the controller
 * drains audio directly to the host. It waits for a full queue before resuming
 * regular synchronization. */
enum { REGULAR_AUDIO = 0, DRAIN_AUDIO = 1, WAIT_AUDIO = 2, MAX_STALLS = 8 };
enum { LOW_WATER_BYTES = 2048, PENDING_WATER_BYTES = 4096, HIGH_WATER_BYTES = 5120 };

/* TwsStream.state */
enum { LINK_SYNCHRONIZED = 2 };

static void tws_discard_clocks(void)
{
    TwsDataState *state = &tws_stream.data;
    ListHead *head = &tws_stream.pending;
    for (ReceivePacket *packet = (ReceivePacket *)head->next, *next; (ListHead *)packet != head;
         packet = next) {
        next = (ReceivePacket *)packet->queue.next;
        if (packet->tws_flags & TWS_ANNOUNCED)
            continue;
        int released = 0;
        do {
            if (packet->clock == state->discard[0]) {
                released = 1;
                tws_list_join(packet->queue.next, packet->queue.previous);
                receive_release(packet);
            }
            if (!--state->discard_count)
                break;
            state->discard[0] = state->discard[1];
        } while (!released);
    }
}

#define AUDIO_CHANNEL(packet) ((packet)->data[2] | (packet)->data[3] << 8)

static inline int pending_audio(uint16_t channel)
{
    int queued = 0;
    interrupt_lock();
    if (tws_stream.state == LINK_SYNCHRONIZED) {
        ListHead *head = &tws_stream.pending;
        LIST_FOR_EACH_SAFE(entry, head)
        {
            ReceivePacket *packet = (ReceivePacket *)entry;
            if (packet->llid == ACL_START && AUDIO_CHANNEL(packet) == channel)
                queued += packet->data[0] | packet->data[1] << 8;
        }
    }
    interrupt_unlock();
    return queued;
}

static inline void drain_audio(LmpConnection *link)
{
    TwsDataState *state = &tws_stream.data;
    state->missing_count = TWS_FLUSH_AUDIO;
    state->acknowledged = 0;
    ListHead *head = &tws_stream.pending;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        next = entry->next;
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (packet->llid == ACL_START && link->audio_channel != AUDIO_CHANNEL(packet))
            continue;
        if (packet->llid == ACL_CONTROL && packet->clock)
            continue;
        tws_list_join(next, entry->previous);
        tws_list_append(entry, &link->link->received);
    }
    controller_post_link(link->link, 1, LINK_PACKET_RECEIVED);
    if ((int)lmp_audio_queued(link) >= HIGH_WATER_BYTES)
        state->audio.recovery = WAIT_AUDIO;
}

static inline void recover_audio(LmpConnection *link)
{
    TwsAudioFlow *audio = &tws_stream.data.audio;
    if (audio->recovery == REGULAR_AUDIO) {
        if ((int)lmp_audio_queued(link) < LOW_WATER_BYTES) {
            if (audio->stalls < MAX_STALLS) {
                if (lmp_audio_space(link))
                    audio->stalls = 0;
                else if (++audio->stalls == MAX_STALLS)
                    audio->recovery = DRAIN_AUDIO;
            }
        } else
            audio->stalls = 0;
    }
    /* A full pending queue resumes draining in this same poll. */
    for (;;) {
        switch (audio->recovery) {
            case DRAIN_AUDIO:
                drain_audio(link);
                return;
            case WAIT_AUDIO:
                if (pending_audio(link->audio_channel) >= PENDING_WATER_BYTES) {
                    *audio = (TwsAudioFlow){.stalls = MAX_STALLS, .recovery = DRAIN_AUDIO};
                    continue;
                }
                if (!--audio->stalls)
                    audio->recovery = REGULAR_AUDIO;
                return;
            default:
                return;
        }
    }
}

int tws_data_build(LmpConnection *link, void *output, int option)
{
    (void)option;
    TwsDataState *state = &tws_stream.data;
    state->received = 0;
    state->offset = 0;
    if (state->discard_count)
        tws_discard_clocks();
    if (!state->enabled || !link->audio_open) {
        state->audio.word = 0;
        if (!state->enabled)
            return 0;
    } else if (!state->discard_count) {
        recover_audio(link);
    }
    TwsDataRequest *request = output;
    request->acknowledged = state->acknowledged;
    /* Snapshot the missing count before publishing the request type. */
    uint8_t count = state->missing_count;
    if (!count)
        return sizeof request->acknowledged;
    request->type = 1;
    request->count = count;
    if (request->count >= TWS_CLOCKS)
        return sizeof *request;
    for (int i = 0; i < request->count; ++i)
        request->clocks[i] = state->missing[i];
    return (int)(sizeof *request + request->count * sizeof *request->clocks);
}

static inline void acknowledge_packets(const TwsDataRequest *request)
{
    ListHead *head = &tws_stream.pending;
    LmpConnection *link = tws_stream.connection;
    unsigned count = request->count;
    const uint32_t *clock = request->clocks;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        next = entry->next;
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (count == TWS_FLUSH_AUDIO) {
            if (link->audio_channel != AUDIO_CHANNEL(packet))
                continue;
        } else {
            if (!(packet->tws_flags & TWS_ANNOUNCED))
                break;
            if (packet->clock != *clock)
                continue;
            ++clock;
            --count;
        }
        tws_list_join(next, entry->previous);
        receive_release(packet);
    }
}

int tws_data_exchange(LmpConnection *link, void *data, int length, void *reply)
{
    if (!reply)
        return 0;
    const TwsDataRequest *request = data;
    TwsDataReply *response = reply;
    TwsDataState *state = &tws_stream.data;
    uint32_t acknowledged = request->acknowledged;
    state->acknowledged = 0;
    response->count = 0;
    response->received = state->received;
    response->offset = state->offset;
    response->ready = radio_rx_ready(link->link);
    TwsDataDescriptor *item = response->entries;
    if (state->discard_count)
        tws_discard_clocks();
    if (length > (int)sizeof request->acknowledged)
        acknowledge_packets(request);
    ListHead *head = &tws_stream.pending;
    LIST_FOR_EACH_SAFE(entry, head)
    {
        ReceivePacket *packet = (ReceivePacket *)entry;
        uint32_t sequence = packet->tws_sequence;
        if (acknowledged && sequence <= acknowledged)
            continue;
        packet->tws_flags |= TWS_ANNOUNCED;
        item->length = packet->length;
        item->clock = packet->clock;
        item->sequence = sequence;
        ++response->count;
        ++item;
    }
    return (int)(sizeof *response + response->count * sizeof *item);
}

REGISTER_TWS_CHANNEL(tws_data_channel, 6) = {
    .id = TWS_DATA_CHANNEL,
    .group = 2,
    .build = tws_data_build,
    .exchange = tws_data_exchange,
    .receive = tws_data_receive,
    .event = tws_data_event,
};

static void tws_data_complete(TransmitPacket *sent)
{
    LmpConnection *link = tws_stream.connection;
    if (!link)
        return;
    uint32_t sequence = sent->payload_header;
    tws_check_rx();
    tws_stream.data.missing_count = 0;
    ListHead *head = &tws_stream.pending;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (!(packet->tws_flags & TWS_ANNOUNCED))
            break;
        next = entry->next;
        if ((packet->tws_flags & TWS_RETRANSMIT) &&
            (!(packet->tws_flags & TWS_COPIED) || packet->offset < packet->length))
            break;
        if (sequence && packet->tws_sequence > sequence)
            break;
        tws_return_packet(link, entry, next);
    }
    tws_resume_rx();
}

static void reset_transfer(void)
{
    TwsDataState *state = &tws_stream.data;
    memset(state, 0, sizeof *state);
    state->enabled = 1;
}

void tws_data_event(LmpConnection *link, int event, void *context)
{
    (void)link;
    switch (event) {
        case TWS_RESET:
            reset_transfer();
            break;
        case TWS_MORE_DATA:
            tws_data_complete(*(TransmitPacket **)context);
            tws_send_pending(NULL);
            break;
        case TWS_LAST_DATA:
            slot_timer_disable(0);
            tws_data_complete(*(TransmitPacket **)context);
            break;
        default:
            break;
    }
}
