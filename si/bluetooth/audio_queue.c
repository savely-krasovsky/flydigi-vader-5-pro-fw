#include "bluetooth/acl_receive.h"
#include "system/interrupt.h"

enum { L2CAP_HEADER = 4, AUDIO_HIGH_WATER = 2048, FULL_RETRIES = 10 };

static uint16_t channel_id(const ReceivePacket *packet)
{
    return packet->data[2] | packet->data[3] << 8;
}

void lmp_discard_audio(LmpConnection *connection)
{
    interrupt_lock();
    ListHead *head = &connection->link->received;
    bool audio = false;
    for (ListHead *entry = head->next, *next; entry != head; entry = next) {
        next = entry->next;
        ReceivePacket *packet = (ReceivePacket *)entry;
        if (packet->llid == ACL_START)
            audio = channel_id(packet) == connection->audio_channel;
        else if (!audio || packet->llid != ACL_CONTINUATION)
            continue;
        if (audio) {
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
    interrupt_unlock();
}

unsigned lmp_audio_queued(LmpConnection *connection)
{
    unsigned received = 0, pending = 0;
    interrupt_lock();
    if (!(connection->state & DETACH_SENT) && connection->audio_open) {
        ListHead *head = &connection->link->received;
        for (ListHead *entry = head->next; entry != head; entry = entry->next) {
            ReceivePacket *packet = (ReceivePacket *)entry;
            if (packet->llid == ACL_START && channel_id(packet) == connection->audio_channel)
                received += packet->data[0] | packet->data[1] << 8;
        }
        head = &connection->pending_acl;
        for (ListHead *entry = head->next; entry != head; entry = entry->next) {
            ReceivePacket *packet = (ReceivePacket *)entry;
            if (packet->audio == 1)
                pending += packet->length - L2CAP_HEADER;
        }
    }
    interrupt_unlock();
    return received + pending;
}

unsigned lmp_audio_space(LmpConnection *connection)
{
    if (!connection || !connection->link)
        return 0;
    RadioLink *link = connection->link;
    unsigned available = radio_voice_space(link->index, connection->audio_packet_size);
    if (radio_rx_ready(link)) {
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
    interrupt_lock();
    if (!link->test)
        radio_drain_rx(link, 0);
    bool ready = !link->rx_pending;
    interrupt_unlock();
    return ready;
}
