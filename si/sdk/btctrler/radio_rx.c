#include "sdk/btctrler/radio_rx.h"
#include "sdk/btctrler/acl_receive.h"
#include "sdk/btctrler/afh.h"
#include "sdk/btctrler/controller_mail.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/packet_type.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/radio_tracking.h"
#include "sdk/btctrler/radio_tx.h"
#include "sdk/btctrler/rx_banks.h"
#include "sdk/btctrler/slots.h"
#include "sdk/btctrler/sniff.h"
#include "kernel/assert.h"
#include <string.h>

enum { FRAME_LIMIT = 2048 };

/* The link raises its own power after this many bad packets in a row. Once the
 * power is at its maximum the count stays at POWER_EXHAUSTED. */
enum { SEQUENCE_ERRORS = 7, POWER_EXHAUSTED = UINT8_MAX };

static bool consume_control(RadioLink *link, RadioFrame *frame, unsigned bank)
{
    const uint8_t *data = link->rx_buffer[bank];
    /* The transaction ID shares the opcode byte. Retain the same sample
     * across the connection lookup. */
    uint8_t header = data[0];
    unsigned opcode = header & ~1u;
    if (opcode == LMP_SET_AFH) {
        /* Read the instant most significant byte first, before sampling
         * the enable flag. The reporting frame owns this command. */
        uint32_t instant = (uint32_t)data[4] << 24 | data[3] << 16 | data[2] << 8 | data[1];
        afh_schedule(link, instant, data[5], data + 6);
        radio_enable_rx(frame, bank);
        return true;
    }
    if (link->link_flags & LINK_TWS)
        return false;
    LmpConnection *connection = lmp_find(link);
    if (!connection)
        return false;
    if (opcode == LMP_UNSNIFF_REQUEST) {
        connection->transaction = header & 1;
        sniff_peer_exit(connection);
    } else if (opcode == LMP_ACCEPTED && data[1] == (LMP_UNSNIFF_REQUEST >> 1)) {
        connection->transaction = header & 1;
        sniff_stopped(connection);
    } else {
        return false;
    }
    radio_enable_rx(link->frame, bank);
    return true;
}

static inline void queue_received(RadioLink *link, ReceivePacket *packet)
{
    receive_enqueue(&link->received, packet);
    controller_post_link(link, 1, LINK_PACKET_RECEIVED);
}

/* A completed ACL bank and a saved partial packet both start with
 * the little-endian L2CAP payload length. Read its high octet first. */
static inline unsigned l2cap_size(unsigned high, unsigned low)
{
    return (high << 8 | low) + L2CAP_HEADER;
}

static ReceivePacket *continuation(RadioLink *link, RadioFrame *frame, unsigned bank,
                                   const uint8_t *data, unsigned length)
{
    ReceivePacket *packet = link->rx;
    if (packet) {
        unsigned total = l2cap_size(packet->data[1], packet->data[0]);
        if (packet->length + length <= total) {
            memcpy(packet->data + packet->length, data, length);
            radio_enable_rx(frame, bank);
            packet->length += length;
            if (packet->length < total)
                return NULL;
            link->rx = NULL;
            return packet;
        }
        receive_release(packet);
        link->rx = NULL;
    }
    radio_enable_rx(frame, bank);
    return NULL;
}

/* Copy a packet out of its bank. A bank stays closed if there is no memory for
 * the packet, or if the link holds back its receiver. */
static void receive_bank(RadioLink *link, uint8_t bank, uint8_t llid, uint16_t length)
{
    /* The frame can change after the completed buffer is published.
     * Keep the sampled payload, then take its rearm descriptor. */
    const volatile RadioLink *active = link;
    const uint8_t *data = active->rx_buffer[bank];
    RadioFrame *frame = active->frame;
    unsigned mask = 1u << bank;
    ReceivePacket *packet;
    bool complete = true;
    if (llid == ACL_START && !link->discard_acl) {
        if (link->rx) {
            receive_release(link->rx);
            link->rx = NULL;
        }
        unsigned capacity = l2cap_size(data[1], data[0]);
        if (capacity >= FRAME_LIMIT) {
            radio_enable_rx(frame, bank);
            link->rx_state &= ~mask;
            link->rx_pending &= ~mask;
            return;
        }
        packet = receive_alloc(link->index, capacity);
        if (length < capacity) {
            link->rx = packet;
            complete = false;
        }
    } else if (llid == ACL_START) {
        packet = receive_alloc(0, length);
    } else if (llid == ACL_CONTROL) {
        packet = receive_alloc(link->index, length);
    } else {
        packet = continuation(link, frame, bank, data, length);
        if (packet)
            queue_received(link, packet);
        return;
    }
    if (!packet) {
        link->rx_pending |= mask;
        link->rx_state |= mask;
        BR23_ASSERT(classic_rx_resumed);
        return;
    }
    packet->length = length;
    packet->llid = llid;
    memcpy(packet->data, data, length);
    if (link->rx_blocked) {
        link->rx_state |= mask;
    } else {
        radio_enable_rx(frame, bank);
        link->rx_state &= ~mask;
    }
    link->rx_pending &= ~mask;
    if (complete)
        queue_received(link, packet);
}

static void bad_status(RadioLink *link, unsigned flags)
{
    if ((flags & (FRAME_RX_SYNC | FRAME_RX_BIT_5)) == FRAME_RX_SYNC ||
        link->sequence_error == POWER_EXHAUSTED)
        return;
    if (++link->sequence_error >= SEQUENCE_ERRORS) {
        link->sequence_error = 0;
        if (radio_set_power(link, true, 1) == POWER_AT_MAXIMUM)
            link->sequence_error = POWER_EXHAUSTED;
    }
}

static void good_packet(RadioLink *link, RadioFrame *frame, unsigned bank, unsigned type,
                        unsigned llid, unsigned length)
{
    switch (type) {
        case PACKET_NULL:
        case PACKET_POLL:
        case PACKET_FHS:
        case PACKET_AUX1: /* has a payload, but not the CRC that ACL data needs */
            radio_enable_rx(frame, bank);
            break;
        default:
            if (!length)
                radio_enable_rx(frame, bank);
            else if (llid != ACL_CONTROL || !consume_control(link, frame, bank))
                receive_bank(link, bank, llid, length);
            break;
    }
}

void radio_process_rx(RadioLink *link, RadioFrame *frame, unsigned first,
                      const RadioRxSnapshot *pending, unsigned slot)
{
    unsigned bank = NO_BANK;
    unsigned updated = 0;
    RadioRxSnapshot ready = *pending;
    for (;;) {
        /* Rearming a stalled bank leaves its snapshot in place.
         * Selection must stop before decoding that same bank again. */
        unsigned previous = bank;
        bank = radio_rx_select(ready, first, previous);
        if (bank == previous)
            break;
        unsigned mask = 1u << bank;
        if ((link->rx_state & mask) && !(link->rx_pending & mask)) {
            if (link->rx_blocked)
                break;
            radio_enable_rx(link->frame, bank);
            link->rx_state &= ~mask;
            continue;
        }
        radio_link_enable(frame, bank, false);
        uint16_t status = frame->rx_status[bank];
        unsigned type = frame_packet_type(status);
        unsigned flags = frame_flags(status);
        uint16_t header = frame->rx_header[bank];
        unsigned llid = frame_payload_llid(header);
        unsigned length = frame_payload_length(header);
        if (slot)
            radio_fill_tx(link);
        if ((flags & FRAME_RX_SYNC) && !updated && slot == 1) {
            radio_track_rx(link);
            updated = 1;
        }
        if (flags == FRAME_RX_GOOD) {
            good_packet(link, frame, bank, type, llid, length);
            if (slot)
                link->supervision_start = classic_clock();
            link->sequence_error = 0;
        } else {
            bad_status(link, flags);
            radio_enable_rx(frame, bank);
        }
        if ((link->rx_pending & mask) || !radio_rx_advance(&ready, bank))
            break;
    }
}
