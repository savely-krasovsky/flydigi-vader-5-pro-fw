#include "bluetooth/tws_data.h"
#include "bluetooth/acl_receive.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_event.h"
#include "reconstruction/ram.h"
#include "system/interrupt.h"
#include <string.h>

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

void tws_data_reset(void)
{
    TwsDataState *state = &controller.tws_data;
    memset(state, 0, sizeof *state);
    state->enabled = 1;
}

static void tws_discard_clocks(void)
{
    TwsDataState *state = &controller.tws_data;
    ListHead *head = &controller.tws_pending;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        next = entry->next;
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (packet->tws_flags & TWS_ANNOUNCED)
            continue;
        bool released;
        do {
            released = packet->clock == state->discard[0];
            if (released) {
                tws_list_join(next, entry->previous);
                receive_release(packet);
            }
            if (!--state->discard_count)
                break;
            state->discard[0] = state->discard[1];
        } while (!released);
    }
}

static inline unsigned audio_channel(const ReceivePacket *packet)
{
    return packet->data[2] | packet->data[3] << 8;
}

static inline int pending_audio(uint16_t channel)
{
    int queued = 0;
    interrupt_lock();
    if (controller.tws_state == LINK_SYNCHRONIZED) {
        ListHead *head = &controller.tws_pending;
        for (ListHead *entry = head->next; entry != head; entry = entry->next) {
            ReceivePacket *packet = (ReceivePacket *)entry;
            if (packet->llid == ACL_START && audio_channel(packet) == channel)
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
        if (packet->llid == ACL_START && audio_channel(packet) != link->audio_channel)
            continue;
        if (packet->llid == ACL_CONTROL && packet->clock)
            continue;
        tws_list_join(next, entry->previous);
        tws_list_append(entry, &link->link->received);
    }
    controller_post_link(link->link, 1, LINK_PACKET_RECEIVED);
    if ((int)lmp_audio_queued(link) >= HIGH_WATER)
        state->recovery = WAIT_AUDIO;
}

static inline void recover_audio(LmpConnection *link)
{
    TwsDataState *state = &controller.tws_data;
    if (!state->recovery) {
        if ((int)lmp_audio_queued(link) >= LOW_WATER) {
            state->stalls = 0;
        } else if (state->stalls < MAX_STALLS) {
            if (lmp_audio_space(link))
                state->stalls = 0;
            else if (++state->stalls == MAX_STALLS)
                state->recovery = DRAIN_AUDIO;
        }
    }
    if (state->recovery == WAIT_AUDIO) {
        if (pending_audio(link->audio_channel) < PENDING_WATER) {
            if (!--state->stalls)
                state->recovery = 0;
            return;
        }
        state->stalls = MAX_STALLS;
        state->recovery = DRAIN_AUDIO;
    }
    if (state->recovery == DRAIN_AUDIO)
        drain_audio(link);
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
        state->stalls = state->recovery = 0;
        if (!state->enabled)
            return 0;
    } else if (!state->discard_count) {
        recover_audio(link);
    }
    TwsDataRequest *request = (TwsDataRequest *)output;
    request->acknowledged = state->acknowledged;
    if (!state->missing_count)
        return sizeof request->acknowledged;
    request->type = 1;
    request->count = state->missing_count;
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
            if (audio_channel(packet) != link->audio_channel)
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
    if (state->discard_count)
        tws_discard_clocks();
    if (length > 4)
        acknowledge_packets(request);
    TwsDataDescriptor *item = response->entries;
    ListHead *head = &controller.tws_pending;
    for (ListHead *entry = head->next; entry != head; entry = entry->next) {
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (acknowledged && packet->tws_sequence <= acknowledged)
            continue;
        packet->tws_flags |= TWS_ANNOUNCED;
        item->length = packet->length;
        item->clock = packet->clock;
        item->sequence = packet->tws_sequence;
        ++response->count;
        ++item;
    }
    return sizeof *response + response->count * sizeof *item;
}
