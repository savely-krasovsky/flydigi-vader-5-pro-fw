#include "bluetooth/tws_data.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_event.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"

/* After eight stalled polls the controller drains audio directly to the
 * host. It waits for a full queue before resuming regular synchronization. */
enum {
    MAX_STALLS = 8,
    DRAIN_AUDIO = 1,
    WAIT_AUDIO = 2,
    LOW_WATER = 2048,
    PENDING_WATER = 4096,
    HIGH_WATER = 5120,
    LINK_SYNCHRONIZED = 2
};

/* BR23 groups the data synchronization callbacks in classic_tws_code.
 * The request builder calls the adjacent discard routine with a short call. */
#pragma code_seg(".text.classic_tws_code.data")
static void tws_discard_clocks(void)
{
    TwsDataState *state = &controller.tws_data;
    ListHead *head = &controller.tws_pending;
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
    if (controller.tws_state == LINK_SYNCHRONIZED) {
        ListHead *head = &controller.tws_pending;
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
    TwsDataState *state = &controller.tws_data;
    state->missing_count = TWS_FLUSH_AUDIO;
    state->acknowledged = 0;
    ListHead *head = &controller.tws_pending;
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
    if ((int)lmp_audio_queued(link) >= HIGH_WATER)
        state->audio.recovery = WAIT_AUDIO;
}

static inline void recover_audio(LmpConnection *link)
{
    TwsAudioFlow *audio = &controller.tws_data.audio;
    if (!audio->recovery) {
        if ((int)lmp_audio_queued(link) < LOW_WATER) {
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
                if (pending_audio(link->audio_channel) >= PENDING_WATER) {
                    *audio = (TwsAudioFlow){.stalls = MAX_STALLS, .recovery = DRAIN_AUDIO};
                    continue;
                }
                if (!--audio->stalls)
                    audio->recovery = 0;
                return;
            default:
                return;
        }
    }
}

int tws_data_build(LmpConnection *link, uint8_t *output, int option)
{
    (void)option;
    TwsDataState *state = &controller.tws_data;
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
    TwsDataRequest *request = (TwsDataRequest *)output;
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
    return sizeof *request + request->count * sizeof *request->clocks;
}

static inline void acknowledge_packets(const TwsDataRequest *request)
{
    ListHead *head = &controller.tws_pending;
    LmpConnection *link = controller.tws_connection;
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

int tws_data_exchange(LmpConnection *link, uint8_t *data, int length, uint8_t *reply)
{
    if (!reply)
        return 0;
    const TwsDataRequest *request = (const TwsDataRequest *)data;
    TwsDataReply *response = (TwsDataReply *)reply;
    TwsDataState *state = &controller.tws_data;
    uint32_t acknowledged = request->acknowledged;
    state->acknowledged = 0;
    response->count = 0;
    response->received = state->received;
    response->offset = state->offset;
    response->ready = radio_rx_ready(link->link);
    TwsDataDescriptor *item = response->entries;
    if (state->discard_count)
        tws_discard_clocks();
    if (length > 4)
        acknowledge_packets(request);
    ListHead *head = &controller.tws_pending;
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
    return sizeof *response + response->count * sizeof *item;
}

#pragma code_seg()

REGISTER_TWS_CHANNEL(tws_data_channel, 6) = {
    .id = TWS_DATA_CHANNEL,
    .group = 2,
    .build = tws_data_build,
    .exchange = tws_data_exchange,
    .receive = tws_data_receive,
    .event = tws_data_event,
};
