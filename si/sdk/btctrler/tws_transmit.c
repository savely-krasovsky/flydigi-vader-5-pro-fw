#include "sdk/btctrler/tws_transmit.h"
#include "base/state.h"
#include "sdk/btctrler/tws_media.h"
#include "sdk/btctrler/tws_stream.h"
#include "sdk/btctrler/tws_transfer.h"
#include "kernel/assert.h"
#include "kernel/buffer.h"
#include <stdbool.h>
#include <string.h>

typedef struct {
    uint8_t type, llid;
    uint16_t length, offset, reserved;
    uint32_t clock, sequence, previous;
    uint8_t data[];
} Fragment;

_Static_assert(sizeof(Fragment) == 20 && offsetof(Fragment, clock) == 8 &&
                   offsetof(Fragment, data) == 20,
               "TWS fragment");

TransmitPacket *tws_tx_alloc(unsigned size)
{
    TransmitPacket *packet = buffer_alloc(tws_stream.tx, size + sizeof *packet);
    if (packet) {
        memset(packet, 0, sizeof *packet);
        packet->llid = ACL_START;
    }
    return packet;
}

/* The peer link is absent in this build. As with the link snapshot, the user
 * queue lives at its member offset from address zero. */
static ListHead *peer_queue(void)
{
    return (ListHead *)offsetof(RadioLink, user);
}

/* Fill in the length and hand the packet to the radio. */
static void queue_packet(TransmitPacket *out, int length)
{
    TwsSyncHeader *header = (TwsSyncHeader *)out->data;
    header->length = length - offsetof(TwsSyncHeader, last);
    out->length = length;
    BR23_ASSERT(header->type == SYNC_DATA);
    transmit_shrink(out, out->length);
    tws_list_append(&out->queue, peer_queue());
}

/* Copy as much of the packet as fits after pos. Return the end of the data. */
static int copy_fragment(TransmitPacket *out, int pos, ReceivePacket *packet, uint32_t previous)
{
    Fragment *part = (Fragment *)(out->data + pos);
    part->type = 0;
    part->llid = packet->llid;
    uint16_t offset = packet->offset;
    int remaining = packet->length - offset;
    part->length = remaining;
    part->offset = offset;
    part->sequence = packet->tws_sequence;
    part->clock = packet->clock;
    part->previous = previous;
    int size = FRAGMENT_LIMIT - pos - (int)sizeof *part;
    if (remaining < size)
        size = remaining;
    memcpy(part->data, packet->data + offset, size);
    packet->tws_flags |= TWS_COPIED;
    packet->offset += size;
    out->payload_header = packet->tws_sequence;
    return pos + (int)sizeof *part + size;
}

void tws_send_pending(TransmitPacket *out)
{
    int length = out ? out->length : 0;
    bool has_data = false;
    uint32_t previous = 0;
    ListHead *head = &tws_stream.pending;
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
            /* Only the first fragment can share a packet, with a list of clocks. */
            if (has_data) {
                queue_packet(out, length);
                out = NULL;
            }
            int pos = (length + 3) / 4 * 4;
            if (!out) {
                out = tws_start_packet(packet->length - packet->offset + sizeof(TwsSyncHeader) +
                                       sizeof(Fragment));
                if (!out)
                    return;
                pos = sizeof(TwsSyncHeader);
            }
            length = copy_fragment(out, pos, packet, previous);
            has_data = true;
            previous = 0;
        } while (packet->offset < packet->length);
        out->event_after = TWS_MORE_DATA;
    }
    if (out) {
        TwsSyncHeader *header = (TwsSyncHeader *)out->data;
        header->last = 1;
        header->acknowledged = tws_stream.data.acknowledged;
        out->event_after = TWS_LAST_DATA;
        queue_packet(out, length);
    }
}

MODULE_STATE uint8_t tws_requests;

unsigned tws_tx_space(void)
{
    return buffer_largest(tws_stream.tx);
}

void tws_request(unsigned task)
{
    tws_requests |= 1u << task;
}
