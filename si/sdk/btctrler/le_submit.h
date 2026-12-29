#ifndef SI_LE_SUBMIT_H
#define SI_LE_SUBMIT_H

#include "sdk/btctrler/le_tx.h"
#include "kernel/assert.h"

/* Events without latency after a packet was queued. */
enum { TX_HOLD = 3 };

LePacket *le_tx_alloc(unsigned size);
void le_tx_wake(LeSlot *slot);
void le_send_control(LeSlot *slot, void (*sent)(void *), uint8_t llid, const uint8_t *payload,
                     int length);

static inline LePacket *le_build_packet(LeRadio *radio, void (*sent)(void *), uint8_t llid,
                                        int length)
{
    BR23_ASSERT(length <= radio->tx_limit);
    LePacket *packet = le_tx_alloc(LE_MAX_PAYLOAD);
    /* RAM starts at address zero on the BR23, so that these writes are
     * harmless when the pool is exhausted. */
    packet->sent = sent;
    packet->type = 0;
    packet->llid = llid;
    packet->length = length;
    BR23_ASSERT(packet);
    return packet;
}

#endif
