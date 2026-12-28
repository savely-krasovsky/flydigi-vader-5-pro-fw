#include "bluetooth/tws_transmit.h"
#include "base/state.h"
#include "bluetooth/tws_media.h"
#include "bluetooth/tws_stream.h"
#include "bluetooth/tws_transfer.h"
#include "kernel/assert.h"
#include "kernel/buffer.h"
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

void tws_send_pending(TransmitPacket *out)
{
    int length = out ? out->length : 0;
    /* The peer link is absent in this build. As with the link snapshot,
     * the user queue lives at its member offset from address zero. */
    ListHead *queue = (ListHead *)offsetof(RadioLink, user);
    int has_data = 0;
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
            if (has_data) {
                TwsSyncHeader *header = (TwsSyncHeader *)out->data;
                header->length = length - 4;
                out->length = length;
                BR23_ASSERT(header->type == SYNC_DATA);
                transmit_shrink(out, out->length);
                tws_list_append(&out->queue, queue);
                out = NULL;
            }
            int pos;
            if (!out) {
                out = tws_start_packet(packet->length - packet->offset + sizeof(TwsSyncHeader) +
                                       sizeof(Fragment));
                if (!out)
                    return;
                pos = sizeof(TwsSyncHeader);
            } else
                pos = (length + 3) / 4 * 4;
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
            memcpy(part->data, (const uint8_t *)packet + (offset + sizeof *packet), size);
            packet->tws_flags |= TWS_COPIED;
            packet->offset += size;
            out->payload_header = packet->tws_sequence;
            length = pos + sizeof *part + size;
            has_data = 1;
            previous = 0;
        } while (packet->offset < packet->length);
        out->event_after = TWS_MORE_DATA;
    }
    if (out) {
        TwsSyncHeader *header = (TwsSyncHeader *)out->data;
        header->last = 1;
        header->acknowledged = tws_stream.data.acknowledged;
        out->event_after = TWS_LAST_DATA;
        out->length = length;
        header->length = length - 4;
        BR23_ASSERT(header->type == SYNC_DATA);
        transmit_shrink(out, out->length);
        tws_list_append(&out->queue, queue);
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
