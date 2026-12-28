#include "bluetooth/acl_receive.h"
#include "bluetooth/afh.h"
#include "bluetooth/classic_clock.h"
#include "bluetooth/controller_mail.h"
#include "bluetooth/exchange.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/radio_link.h"
#include "bluetooth/radio_tx.h"
#include "bluetooth/rx_banks.h"
#include "bluetooth/sniff.h"
#include "bluetooth/sniff_schedule.h"
#include "system/fault.h"
#include <string.h>

enum {
    L2CAP_HEADER = 4,
    FRAME_LIMIT = 2048,
    PACKET_NULL = 0,
    PACKET_POLL = 1,
    PACKET_FHS = 2,
    PACKET_AUX1 = 9,
};

static bool consume_control(RadioLink *link, RadioFrame *frame, unsigned bank)
{
    const uint8_t *data = link->rx_buffer[bank];
    /* The transaction ID shares the opcode byte. Retain the same sample
     * across the connection lookup. */
    uint8_t header = data[0];
    unsigned opcode = header & 0xfe;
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
    /* Form the queue address only for complete packets. The controller
     * keeps the owning link live across both calls. */
    register RadioLink *owner __asm__("r12") = link;
    __asm__("" : "+r"(owner));
    receive_enqueue(&owner->received, packet);
    controller_post_link(owner, 1, LINK_PACKET_RECEIVED);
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

/* A completed packet is handed to the controller at one common point.
 * Partial packets stay on the link until their last continuation. */
static void receive_bank(RadioLink *link, uint8_t bank, uint8_t llid, uint16_t length)
{
    /* The frame can change after the completed buffer is published.
     * Keep the sampled payload, then take its rearm descriptor. */
    const volatile RadioLink *active = link;
    const uint8_t *data = active->rx_buffer[bank];
    RadioFrame *frame = active->frame;
    ReceivePacket *packet;
    bool complete = true;
    if (llid == ACL_START) {
        if (link->discard_acl) {
            packet = receive_alloc(0, length);
        } else {
            if (link->rx) {
                receive_release(link->rx);
                link->rx = NULL;
            }
            unsigned capacity = l2cap_size(data[1], data[0]);
            if (capacity >= FRAME_LIMIT) {
                unsigned mask = 1u << bank;
                radio_enable_rx(frame, bank);
                link->rx_state &= ~mask;
                link->rx_pending &= ~mask;
                return;
            }
            packet = receive_alloc(link->index, capacity);
            /* Keep the received length live through the allocation. */
            __asm__ volatile("" : : "r"(length));
            if (length < capacity) {
                link->rx = packet;
                complete = false;
            }
        }
    } else if (llid == ACL_CONTROL) {
        packet = receive_alloc(link->index, length);
    } else {
        packet = continuation(link, frame, bank, data, length);
        if (!packet)
            return;
        goto deliver;
    }
    if (!packet) {
        link->rx_pending |= 1u << bank;
        link->rx_state |= 1u << bank;
        if (!classic_rx_resumed) {
            cpu_assert_debug();
            for (;;) {
            }
        }
        return;
    }
    packet->length = length;
    packet->llid = llid;
    memcpy(packet->data, data, length);
    if (link->rx_blocked)
        link->rx_state |= 1u << bank;
    else {
        radio_enable_rx(frame, bank);
        link->rx_state &= ~(1u << bank);
    }
    link->rx_pending &= ~(1u << bank);
    if (!complete)
        return;
deliver:
    queue_received(link, packet);
}

static void bad_status(RadioLink *link, unsigned status)
{
    if ((status & 0x22) == RX_SYNC || link->sequence_error == UINT8_MAX)
        return;
    if (++link->sequence_error >= 7) {
        link->sequence_error = 0;
        if (radio_set_power(link, true, 1) == 2)
            link->sequence_error = UINT8_MAX;
    }
}

void radio_process_rx(RadioLink *link, RadioFrame *frame, unsigned first,
                      const RadioRxSnapshot *pending, unsigned slot)
{
    unsigned bank = UINT8_MAX;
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
        unsigned type = status & 15;
        uint8_t flags = status >> 8;
        uint16_t header = frame->rx_header[bank];
        unsigned llid = header & 3;
        unsigned length = (header >> 3) & 1023;
        if (slot)
            radio_fill_tx(link);
        /* The TX callback can replace the live descriptor. Keep the slot
         * and the sampled status in separate registers across the sync test. */
        __asm__ volatile("" : : "r"(slot), "r"(status));
        if ((flags & RX_SYNC) && !updated && slot == 1) {
            radio_track_rx(link);
            updated = 1;
        }
        /* Keep both pending controls live across packet dispatch. */
        __asm__ volatile("" : : "r"(ready.low), "r"(ready.high));
        if (flags == RX_GOOD) {
            switch (type) {
                case PACKET_NULL:
                case PACKET_POLL:
                case PACKET_FHS:
                    radio_enable_rx(frame, bank);
                    break;
                case PACKET_AUX1:
                    /* AUX1 has a payload but lacks the CRC required for ACL delivery. */
                    radio_enable_rx(frame, bank);
                    break;
                default:
                    if (!length)
                        radio_enable_rx(frame, bank);
                    else if (llid != ACL_CONTROL || !consume_control(link, frame, bank))
                        receive_bank(link, bank, llid, length);
                    break;
            }
            if (slot)
                link->supervision_start = classic_clock();
            link->sequence_error = 0;
        } else {
            bad_status(link, flags);
            radio_enable_rx(frame, bank);
        }
        if (link->rx_pending & mask)
            break;
        if (bank) {
            ready.high = 0;
            if (!ready.low)
                break;
        } else {
            ready.low = 0;
            if (!ready.high)
                break;
        }
    }
}
