#include "bluetooth/tws_data.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/slot_timer.h"
#include "reconstruction/ram.h"
#include "system/fault.h"
#include <string.h>

enum { RX_DRAINED = 1, RX_RESUMED, FRAGMENT_LIMIT = 679, SYNC_DATA = 1, CLOCK_LIST = 1 };

typedef struct {
    uint16_t length;
    uint8_t channel, type, last, reserved[3];
    uint32_t acknowledged;
} SyncHeader;

typedef struct {
    uint8_t type, llid;
    uint16_t length, offset, reserved;
    uint32_t clock, sequence, previous;
    uint8_t data[];
} Fragment;

typedef struct {
    uint8_t type, count;
    uint16_t reserved;
    uint32_t clocks[];
} ClockList;

_Static_assert(sizeof(SyncHeader) == 12 && offsetof(SyncHeader, acknowledged) == 8,
               "TWS data header");
_Static_assert(sizeof(Fragment) == 20 && offsetof(Fragment, clock) == 8 &&
                   offsetof(Fragment, data) == 20 && sizeof(ClockList) == 4,
               "TWS fragments");

static void tws_check_rx(void)
{
    if (!controller.tws_rx_state) {
        ListHead *head = &controller.tws_connection->link->received;
        if (head->next == head)
            controller.tws_rx_state = RX_DRAINED;
    }
}

static inline TransmitPacket *start_packet(unsigned size)
{
    TransmitPacket *packet = tws_tx_alloc(size);
    if (packet) {
        SyncHeader *header = (SyncHeader *)packet->data;
        header->channel = TWS_DATA_CHANNEL;
        header->type = SYNC_DATA;
        header->last = 0;
        header->acknowledged = 0;
    }
    return packet;
}

static inline void queue_packet(TransmitPacket *packet, int length)
{
    SyncHeader *header = (SyncHeader *)packet->data;
    packet->length = length;
    header->length = length - 4;
    if (header->type != SYNC_DATA) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    transmit_shrink(packet, packet->length);
    /* The peer link is absent in this build. As with the link snapshot,
     * the controller uses the member at its offset from address zero. */
    tws_list_append(&packet->queue, (ListHead *)offsetof(RadioLink, user));
}

static void tws_send_pending(TransmitPacket *out)
{
    int length = out ? out->length : 0;
    bool has_data = false;
    uint32_t previous = 0;
    ListHead *head = &controller.tws_pending;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (!(packet->tws_flags & TWS_ANNOUNCED))
            break;
        next = entry->next;
        if (packet->tws_flags & TWS_COPIED) {
            previous = 0;
            if (packet->offset == packet->length)
                continue;
        }
        if (!(packet->tws_flags & TWS_RETRANSMIT)) {
            if (packet->clock)
                previous = packet->clock;
            continue;
        }
        do {
            if (has_data) {
                queue_packet(out, length);
                out = NULL;
            }
            if (!out) {
                out = start_packet(packet->length - packet->offset + sizeof(SyncHeader) +
                                   sizeof(Fragment));
                if (!out)
                    return;
                length = sizeof(SyncHeader);
            }
            int pos = (length + 3) / 4 * 4;
            Fragment *part = (Fragment *)(out->data + pos);
            part->type = 0;
            part->llid = packet->llid;
            int remaining = packet->length - packet->offset;
            part->length = remaining;
            part->offset = packet->offset;
            part->sequence = packet->tws_sequence;
            part->clock = packet->clock;
            part->previous = previous;
            int size = FRAGMENT_LIMIT - pos - (int)sizeof *part;
            if (remaining < size)
                size = remaining;
            memcpy(part->data, packet->data + packet->offset, size);
            packet->tws_flags |= TWS_COPIED;
            packet->offset += size;
            out->payload_header = packet->tws_sequence;
            length = pos + sizeof *part + size;
            has_data = true;
            previous = 0;
        } while (packet->offset < packet->length);
        out->event_after = TWS_MORE_DATA;
    }
    if (out) {
        SyncHeader *header = (SyncHeader *)out->data;
        header->last = 1;
        header->acknowledged = controller.tws_data.acknowledged;
        out->event_after = TWS_LAST_DATA;
        queue_packet(out, length);
    }
}

static void tws_resume_rx(void)
{
    if (controller.tws_rx_state == RX_RESUMED &&
        !controller_post_link(controller.tws_connection->link, 1, LINK_PACKET_RECEIVED))
        controller.tws_rx_state = 0;
}

static inline void return_packet(LmpConnection *link, ListHead *entry, ListHead *next)
{
    tws_list_join(next, entry->previous);
    tws_list_append(entry, &link->link->received);
    if (controller.tws_rx_state == RX_DRAINED)
        controller.tws_rx_state = RX_RESUMED;
}

void tws_data_receive(LmpConnection *link, uint8_t *data, int length)
{
    (void)length;
    TransmitPacket *out;
    TwsDataReply *reply = (TwsDataReply *)data;
    TwsDataState *state = &controller.tws_data;
    state->missing_count = 0;
    tws_check_rx();
    TwsDataDescriptor *item = reply->entries;
    ListHead *head = &controller.tws_pending;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        ReceivePacket *packet = (ReceivePacket *)entry;
        next = entry->next;
        if (packet->tws_flags & TWS_ANNOUNCED) {
            if (reply->received && packet->tws_sequence <= reply->received) {
                if (packet->tws_sequence == reply->received && reply->offset < packet->length) {
                    packet->offset = reply->offset;
                } else {
                    packet->tws_flags &= ~TWS_RETRANSMIT;
                    return_packet(link, entry, next);
                }
            } else if (reply->count && item->clock == packet->clock) {
                packet->tws_flags &= ~TWS_RETRANSMIT;
                state->acknowledged = item->sequence;
                --reply->count;
                ++item;
            }
            continue;
        }

        packet->tws_flags |= TWS_ANNOUNCED;
        if (!reply->count && !reply->ready) {
            packet->tws_flags &= ~TWS_ANNOUNCED;
            break;
        }
        int index = 0;
        while (index < reply->count && item[index].clock != packet->clock)
            ++index;
        if (index == reply->count) {
            packet->tws_flags |= TWS_RETRANSMIT;
            continue;
        }
        state->acknowledged = item[index].sequence;
        if (!index)
            packet->tws_flags &= ~TWS_RETRANSMIT;
        for (int i = 0; i < index; ++i) {
            if (state->missing_count >= TWS_CLOCKS)
                goto send;
            state->missing[state->missing_count++] = item[i].clock;
        }
        reply->count -= index + 1;
        item += index + 1;
    }
send:
    out = start_packet(FRAGMENT_LIMIT);
    if (!out)
        return;
    /* Leave the newest two descriptors for the next exchange. */
    while (reply->count >= 3 && state->missing_count < TWS_CLOCKS) {
        state->missing[state->missing_count++] = item++->clock;
        --reply->count;
    }
    unsigned size = sizeof(SyncHeader);
    if (state->missing_count) {
        ClockList *list = (ClockList *)(out->data + size);
        list->type = CLOCK_LIST;
        list->count = state->missing_count;
        for (unsigned i = 0; i < list->count; ++i)
            list->clocks[i] = state->missing[i];
        size += sizeof *list + list->count * sizeof *list->clocks;
    }
    out->length = size;
    tws_send_pending(out);
    tws_resume_rx();
}

static void tws_data_complete(TransmitPacket *sent)
{
    LmpConnection *link = controller.tws_connection;
    if (!link)
        return;
    uint32_t sequence = sent->payload_header;
    tws_check_rx();
    controller.tws_data.missing_count = 0;
    ListHead *head = &controller.tws_pending;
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
        return_packet(link, entry, next);
    }
    tws_resume_rx();
}

void tws_data_event(LmpConnection *link, int event, void *context)
{
    (void)link;
    switch (event) {
        case TWS_RESET:
            memset(&controller.tws_data, 0, sizeof controller.tws_data);
            controller.tws_data.enabled = 1;
            break;
        case TWS_LAST_DATA:
            slot_timer_disable(0);
            tws_data_complete(*(TransmitPacket **)context);
            break;
        case TWS_MORE_DATA:
            tws_data_complete(*(TransmitPacket **)context);
            tws_send_pending(NULL);
            break;
    }
}
