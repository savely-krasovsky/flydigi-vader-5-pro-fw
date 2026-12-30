#include "btctrler/audio_queue.h"
#include "btctrler/acl_receive.h"
#include "btctrler/voice_packet.h"
#include "kernel/interrupt.h"

enum { AUDIO_HIGH_WATER = 2048, FULL_RETRIES = 10 };

/* The drop budget and the packet count span both synchronous links. */
void radio_voice_trim(void)
{
    LmpConnection *connection = connections;
    unsigned dropped = 0;
    uint8_t limit = 2;
    unsigned queued = 0;
    for (; connection < connections + BR_EDR_LINKS; ++connection) {
        if (!connection->esco)
            continue;
        local_irq_disable();
        EscoLink *voice = connection->link->esco;
        ListHead *queue = &voice->receive;
        for (ListHead *item = queue->next; item != queue; item = item->next)
            queued++;
        if (queued == 1)
            limit = 1;
        for (ListHead *item = queue->next, *next; dropped != limit && item != &voice->receive;
             item = next) {
            /* The next item survives the release, but the eSCO
             * queue owner may change before the following visit. */
            next = item->next;
            list_join(next, item->previous);
            receive_release((ReceivePacket *)item);
            dropped++;
            voice = connection->link->esco;
        }
        local_irq_enable();
    }
}

#define L2CAP_CHANNEL(packet) ((packet)->data[2] | (packet)->data[3] << 8)

void lmp_discard_audio(LmpConnection *connection)
{
    local_irq_disable();
    ListHead *head = &connection->link->received;
    bool audio = false;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        next = entry->next;
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (packet->llid == ACL_START) {
            if (connection->audio_channel != L2CAP_CHANNEL(packet)) {
                audio = false;
                continue;
            }
            list_join(next, entry->previous);
            receive_release(packet);
            audio = true;
        } else if (audio && packet->llid == ACL_CONTINUATION) {
            list_join(next, entry->previous);
            receive_release(packet);
        }
    }
    head = &connection->pending_acl;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        next = entry->next;
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (packet->audio == 1) {
            list_join(next, entry->previous);
            receive_release(packet);
        }
    }
    local_irq_enable();
}

unsigned lmp_audio_queued(LmpConnection *connection)
{
    unsigned received = 0, pending = 0;
    local_irq_disable();
    if ((connection->state & DETACH_SENT) || !connection->audio_open) {
        local_irq_enable();
        return 0;
    }
    const ListHead *head = &connection->link->received;
    for (const ReceivePacket *packet = (const ReceivePacket *)head->next;
         (const ListHead *)packet != head; packet = (const ReceivePacket *)packet->queue.next) {
        if (packet->llid == ACL_START && connection->audio_channel == L2CAP_CHANNEL(packet))
            received += packet->data[0] | packet->data[1] << 8;
    }
    head = &connection->pending_acl;
    for (const ReceivePacket *packet = (const ReceivePacket *)head->next;
         (const ListHead *)packet != head; packet = (const ReceivePacket *)packet->queue.next) {
        if (packet->audio == 1)
            pending += packet->length - L2CAP_HEADER;
    }
    local_irq_enable();
    return received + pending;
}

unsigned lmp_audio_space(LmpConnection *connection)
{
    if (!connection || !connection->link)
        return 0;
    unsigned size = connection->audio_packet_size;
    int available = (int)radio_voice_space(connection->link->index, size);
    if (radio_rx_ready(connection->link)) {
        if (available > AUDIO_HIGH_WATER)
            connection->rx_full = 0;
    } else if (++connection->rx_full >= FULL_RETRIES) {
        connection->rx_full = 0;
        return 0;
    }
    return available;
}

bool radio_rx_ready(RadioLink *link)
{
    local_irq_disable();
    if (!link->test)
        radio_drain_rx(link, 0);
    bool ready = !link->rx_pending;
    local_irq_enable();
    return ready;
}
