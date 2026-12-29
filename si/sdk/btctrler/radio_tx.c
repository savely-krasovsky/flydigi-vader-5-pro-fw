#include "sdk/btctrler/radio_tx.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/rx_banks.h"
#include "sdk/btctrler/slots.h"
#include "kernel/assert.h"
#include "kernel/interrupt.h"

typedef struct {
    uint16_t bytes, type, slots;
} AclFormat;

enum { ACL_FORMATS = 6 };

static const AclFormat basic_acl[ACL_FORMATS] = {
    {17, PACKET_DM1, 1},  {27, PACKET_DH1, 1},  {121, PACKET_DM3, 3},
    {183, PACKET_DH3, 3}, {224, PACKET_DM5, 5}, {339, PACKET_DH5, 5},
};

static const AclFormat enhanced_acl[ACL_FORMATS] = {
    {54, PACKET_2_DH1, 1},  {83, PACKET_3_DH1, 1},  {367, PACKET_2_DH3, 3},
    {552, PACKET_3_DH3, 3}, {679, PACKET_2_DH5, 5}, {1021, PACKET_3_DH5, 5},
};

static void complete(RadioLink *link, TransmitPacket *packet)
{
    if (packet->llid == ACL_CONTROL && radio_accepts_edr(packet))
        radio_frame_edr(link->frame, true);
    if (packet->actions & LMP_POWER)
        link->power_control.flags &= ~LINK_POWER_PENDING;
    if (packet->actions & LMP_UNSNIFF)
        link->mode_flags |= MODE_UNSNIFF_SENT;
    radio_change_encryption(link->frame, packet->encryption_after);
    if (packet->max_slots_after)
        link->max_slots = packet->max_slots_after;
    if (packet->event_after) {
        if (link->link_flags & LINK_TWS)
            return;
        controller_post_link(link, 1, packet->event_after);
    }
    transmit_release(packet);
}

static const AclFormat *select_format(int remaining, uint8_t edr, uint8_t max_slots)
{
    BR23_ASSERT(max_slots);
    const AclFormat *formats = edr == 0 ? basic_acl : enhanced_acl;
    unsigned i;
    for (i = 0; i < ACL_FORMATS && formats[i].slots <= max_slots; ++i) {
        if (formats[i].bytes >= remaining)
            return &formats[i];
    }
    /* Every nonzero slot budget admits at least the first format. */
    return &formats[i - 1];
}

static void send_fragment(RadioLink *link, RadioFrame *frame, unsigned bank, TransmitPacket *packet)
{
    int remaining = packet->length - packet->offset;
    const AclFormat *format = select_format(remaining, frame->mode & FRAME_EDR, link->max_slots);
    int size = remaining < format->bytes ? remaining : format->bytes;
    unsigned llid = !packet->offset && packet->llid == ACL_START ? ACL_START : ACL_CONTINUATION;
    radio_tx_prepare(frame, bank, packet->data + packet->offset, size, llid, format->type);
    packet->offset += size;
}

static TransmitPacket *submit(RadioLink *link, unsigned bank)
{
    TransmitPacket *packet = transmit_front(&link->control);
    if (!packet && link->acl_enabled)
        packet = transmit_front(&link->user);
    if (!packet)
        return NULL;

    RadioFrame *frame = link->frame;
    radio_change_encryption(frame, packet->encryption_before);
    if (packet->event_before)
        controller_post_link(link, 1, packet->event_before);

    if (packet->llid == ACL_START || packet->llid == ACL_CONTINUATION) {
        send_fragment(link, frame, bank, packet);
    } else if (packet->llid == ACL_CONTROL && !(link->link_flags & LINK_TWS)) {
        radio_tx_prepare(frame, bank, packet->data, packet->length, ACL_CONTROL,
                         packet->packet_type);
        packet->offset = packet->length;
    } else {
        cpu_assert_debug();
    }
    if (packet->length == packet->offset)
        radio_queue_detach(&packet->queue);

    interrupt_lock();
    interrupt_lock();
    if (!coexistence_timer) {
        coexistence_timer = slot_timer_allocate();
        slot_timer_set(coexistence_timer, radio_coexistence, NULL, COEXISTENCE_SLOTS);
    }
    interrupt_unlock();
    radio_tx_clear(frame, bank);
    interrupt_unlock();
    return packet;
}

void radio_fill_tx(void *context)
{
    RadioLink *link = context;
    RadioFrame *frame = link->frame;
    uint8_t banks[2] = {NO_BANK, NO_BANK};
    if (link->link_flags & LINK_TX_BUSY)
        return;
    link->link_flags |= LINK_TX_BUSY;
    interrupt_lock();
    unsigned toggle = frame->tx_toggle & 1;
    uint8_t first = frame->tx_control[0];
    uint8_t second = frame->tx_control[1];
    (void)frame->link_control[0];
    (void)frame->link_control[1];
    if (toggle != (frame->tx_toggle & 1)) {
        link->link_flags &= ~LINK_TX_BUSY;
        interrupt_unlock();
        return;
    }
    interrupt_unlock();

    /* Keep the DMA order, including unavailable banks. An empty first
     * position prevents a new packet from starting in the second one. */
    for (unsigned i = 0; i < 2; ++i) {
        if (toggle) {
            if (second & FRAME_BANK_DONE)
                banks[i] = toggle;
            toggle = 0;
        } else {
            if (first & FRAME_BANK_DONE)
                banks[i] = toggle;
            toggle = 1;
        }
    }

    /* A fragmented ACL packet may be owned by both banks. Retire it
     * only when the other bank has dropped its reference as well. */
    TransmitPacket *previous = NULL;
    for (unsigned n = 0; n != 2; ++n) {
        unsigned bank = banks[n];
        if (bank == NO_BANK)
            continue;
        TransmitPacket *packet = link->tx[bank];
        if (packet && packet != link->tx[!bank] && packet->offset == packet->length)
            complete(link, packet);
        previous = n == 0 || previous ? submit(link, bank) : NULL;
        link->tx[bank] = previous;
    }
    link->link_flags &= ~LINK_TX_BUSY;
}

bool radio_tx_empty(RadioLink *link)
{
    interrupt_lock();
    if (!link->test)
        radio_fill_tx(link);
    bool empty = !link->tx[0] && !link->tx[1] && radio_queue_empty(&link->control) &&
                 radio_queue_empty(&link->user);
    interrupt_unlock();
    return empty;
}
