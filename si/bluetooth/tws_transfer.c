#include "bluetooth/tws_transfer.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/lmp_event.h"

typedef struct {
    uint8_t type, count;
    uint16_t reserved;
    uint32_t clocks[];
} ClockList;

_Static_assert(sizeof(ClockList) == 4, "TWS clock list");

void tws_check_rx(void)
{
    if (!controller.tws_rx_state) {
        ListHead *head = &controller.tws_connection->link->received;
        if (head->next == head)
            controller.tws_rx_state = RX_DRAINED;
    }
}

#pragma code_seg(".text.classic_tws_code.transfer")
void tws_resume_rx(void)
{
    if (controller.tws_rx_state == RX_RESUMED &&
        !controller_post_link(controller.tws_connection->link, 1, LINK_PACKET_RECEIVED))
        controller.tws_rx_state = 0;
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
                    tws_return_packet(link, entry, next);
                }
            } else if (reply->count && packet->clock == item->clock) {
                packet->tws_flags &= ~TWS_RETRANSMIT;
                state->acknowledged = item->sequence;
                --reply->count;
                ++item;
            }
            continue;
        }

        packet->tws_flags |= TWS_ANNOUNCED;
        int count = reply->count;
        if (!count) {
            if (!reply->ready) {
                packet->tws_flags &= ~TWS_ANNOUNCED;
                break;
            }
            packet->tws_flags |= TWS_RETRANSMIT;
            continue;
        }
        if (packet->clock == item->clock) {
            state->acknowledged = item->sequence;
            reply->count = count - 1;
            ++item;
            packet->tws_flags &= ~TWS_RETRANSMIT;
            continue;
        }
        /* A later match acknowledges its sequence and requests the
         * clocks of any descriptors skipped before it. */
        for (int index = 1; index < count; ++index) {
            if (item[index].clock == packet->clock) {
                state->acknowledged = item[index].sequence;
                for (int j = 0; j < index; ++j) {
                    if (state->missing_count >= TWS_CLOCKS)
                        goto send;
                    state->missing[state->missing_count++] = item[j].clock;
                }
                item += index + 1;
                reply->count = count - (index + 1);
                goto next_packet;
            }
        }
        packet->tws_flags |= TWS_RETRANSMIT;
    next_packet:
        continue;
    }
send:
    out = tws_start_packet(FRAGMENT_LIMIT);
    if (!out)
        return;
    /* Leave the newest two descriptors for the next exchange. */
    unsigned size = sizeof(TwsSyncHeader);
    uint8_t missing = state->missing_count;
    uint8_t remaining = reply->count;
    for (uint8_t index = missing; remaining >= 3; ++index) {
        if (index >= TWS_CLOCKS)
            goto emit_clocks;
        uint32_t clock = item++->clock;
        state->missing_count = ++missing;
        state->missing[index] = clock;
        reply->count = --remaining;
    }
    if (!missing)
        goto transmit;
emit_clocks:
    {
        ClockList *list = (ClockList *)(out->data + size);
        list->type = CLOCK_LIST;
        list->count = missing;
        for (int i = 0; i < list->count; ++i)
            list->clocks[i] = state->missing[i];
        size += sizeof *list + list->count * sizeof *list->clocks;
    }
transmit:
    out->length = size;
    tws_send_pending(out);
    tws_resume_rx();
}

#pragma code_seg()
