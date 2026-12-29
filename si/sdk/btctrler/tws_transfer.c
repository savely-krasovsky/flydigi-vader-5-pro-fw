#include "sdk/btctrler/tws_transfer.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/tws_stream.h"
#include "sdk/btctrler/tws_transmit.h"

typedef struct {
    uint8_t type, count;
    uint16_t reserved;
    uint32_t clocks[];
} ClockList;

/* The newest descriptors that are left for the next exchange. */
enum { NEWEST_PACKETS = 2 };

_Static_assert(sizeof(ClockList) == 4, "TWS clock list");

void tws_check_rx(void)
{
    if (!tws_stream.rx_state) {
        ListHead *head = &tws_stream.connection->link->received;
        if (head->next == head)
            tws_stream.rx_state = RX_DRAINED;
    }
}

void tws_resume_rx(void)
{
    if (tws_stream.rx_state == RX_RESUMED &&
        !controller_post_link(tws_stream.connection->link, 1, LINK_PACKET_RECEIVED))
        tws_stream.rx_state = 0;
}

enum MatchResult { MATCH_NONE, MATCH_FOUND, MATCH_FULL };

/* A later match acknowledges its sequence and requests the clocks of any
 * descriptors skipped before it, as long as they fit. */
static enum MatchResult match_later(TwsDataReply *reply, TwsDataDescriptor **next, uint32_t clock)
{
    TwsDataState *state = &tws_stream.data;
    TwsDataDescriptor *item = *next;
    for (int index = 1; index < reply->count; ++index) {
        if (item[index].clock != clock)
            continue;
        state->acknowledged = item[index].sequence;
        for (int skipped = 0; skipped < index; ++skipped) {
            if (state->missing_count >= TWS_CLOCKS)
                return MATCH_FULL;
            state->missing[state->missing_count++] = item[skipped].clock;
        }
        *next = item + index + 1;
        reply->count -= index + 1;
        return MATCH_FOUND;
    }
    return MATCH_NONE;
}

/* The peer knows about this packet. It may have it already, or have a part. */
static void settle_announced(LmpConnection *link, ReceivePacket *packet, ListHead *following,
                             TwsDataReply *reply, TwsDataDescriptor **next)
{
    if (reply->received && packet->tws_sequence <= reply->received) {
        if (packet->tws_sequence == reply->received && reply->offset < packet->length) {
            packet->offset = reply->offset;
        } else {
            packet->tws_flags &= ~TWS_RETRANSMIT;
            tws_return_packet(link, &packet->queue, following);
        }
    } else if (reply->count && packet->clock == (*next)->clock) {
        packet->tws_flags &= ~TWS_RETRANSMIT;
        tws_stream.data.acknowledged = (*next)->sequence;
        --reply->count;
        ++*next;
    }
}

/* Compare the packets of both sides. Mark the ones to send and note the clocks of
 * the ones to ask for. Return the first descriptor that was not used. */
static TwsDataDescriptor *compare_packets(LmpConnection *link, TwsDataReply *reply)
{
    TwsDataDescriptor *item = reply->entries;
    ListHead *head = &tws_stream.pending;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        ReceivePacket *packet = (ReceivePacket *)entry;
        next = entry->next;
        if (packet->tws_flags & TWS_ANNOUNCED) {
            settle_announced(link, packet, next, reply, &item);
            continue;
        }

        packet->tws_flags |= TWS_ANNOUNCED;
        if (!reply->count) {
            if (!reply->ready) {
                packet->tws_flags &= ~TWS_ANNOUNCED;
                break;
            }
            packet->tws_flags |= TWS_RETRANSMIT;
            continue;
        }
        if (packet->clock == item->clock) {
            tws_stream.data.acknowledged = item->sequence;
            --reply->count;
            ++item;
            packet->tws_flags &= ~TWS_RETRANSMIT;
            continue;
        }
        enum MatchResult match = match_later(reply, &item, packet->clock);
        if (match == MATCH_FULL)
            break;
        if (match == MATCH_NONE)
            packet->tws_flags |= TWS_RETRANSMIT;
    }
    return item;
}

/* Ask for the packets that only the peer has, except for the newest ones, which
 * may still arrive before the next exchange. */
static void request_remaining(TwsDataReply *reply, const TwsDataDescriptor *item)
{
    TwsDataState *state = &tws_stream.data;
    while (reply->count > NEWEST_PACKETS && state->missing_count < TWS_CLOCKS) {
        state->missing[state->missing_count++] = item++->clock;
        --reply->count;
    }
}

/* Append the list of missing clocks and return its size. */
static unsigned append_clocks(TransmitPacket *out, unsigned offset)
{
    const TwsDataState *state = &tws_stream.data;
    ClockList *list = (ClockList *)(out->data + offset);
    list->type = CLOCK_LIST;
    list->count = state->missing_count;
    for (int i = 0; i < list->count; ++i)
        list->clocks[i] = state->missing[i];
    return sizeof *list + list->count * sizeof *list->clocks;
}

void tws_data_receive(LmpConnection *link, void *data, int length)
{
    (void)length;
    TwsDataReply *reply = data;
    tws_stream.data.missing_count = 0;
    tws_check_rx();
    const TwsDataDescriptor *item = compare_packets(link, reply);
    TransmitPacket *out = tws_start_packet(FRAGMENT_LIMIT);
    if (!out)
        return;
    request_remaining(reply, item);
    unsigned size = sizeof(TwsSyncHeader);
    if (tws_stream.data.missing_count)
        size += append_clocks(out, size);
    out->length = size;
    tws_send_pending(out);
    tws_resume_rx();
}
