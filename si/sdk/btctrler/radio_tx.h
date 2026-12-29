#ifndef SI_RADIO_TX_H
#define SI_RADIO_TX_H

#include "sdk/btctrler/baseband.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/radio_frame.h"

/* encryption_before and encryption_after of a packet */
static inline void radio_change_encryption(RadioFrame *frame, unsigned mode)
{
    if (mode & ENCRYPT_CHANGE)
        radio_frame_encryption(frame, mode & ENCRYPT_RX ? 1 : 0, mode & ENCRYPT_TX);
}

/* The link sends at the enhanced rates from the moment it accepts them. */
static inline bool radio_accepts_edr(const TransmitPacket *packet)
{
    return packet->data[0] >= LMP_ESCAPE_EXTENDED && packet->data[1] == LMP_EXT_ACCEPTED &&
           packet->data[3] == LMP_EXT_PACKET_TABLE;
}

void radio_fill_tx(void *context);
bool radio_tx_empty(RadioLink *link);

#endif
