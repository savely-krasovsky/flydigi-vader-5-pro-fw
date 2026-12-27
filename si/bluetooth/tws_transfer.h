#ifndef SI_TWS_TRANSFER_H
#define SI_TWS_TRANSFER_H

#include "bluetooth/tws_data.h"
#include "reconstruction/ram.h"

enum { RX_DRAINED = 1, RX_RESUMED, FRAGMENT_LIMIT = 679, SYNC_DATA = 1, CLOCK_LIST = 1 };

typedef struct {
    uint16_t length;
    uint8_t channel, type, last, reserved[3];
    uint32_t acknowledged;
} TwsSyncHeader;

_Static_assert(sizeof(TwsSyncHeader) == 12 && offsetof(TwsSyncHeader, acknowledged) == 8,
               "TWS data header");

void tws_check_rx(void);
void tws_resume_rx(void);
void tws_send_pending(TransmitPacket *out);

/* BR23 keeps the data transfer callbacks in classic_tws_code. Both
 * packet builders share the same wire header and receive queue rules. */
#pragma code_seg(".text.classic_tws_code.transfer")
static inline TransmitPacket *tws_start_packet(unsigned size)
{
    TransmitPacket *packet = tws_tx_alloc(size);
    if (packet) {
        TwsSyncHeader *header = (TwsSyncHeader *)packet->data;
        header->channel = TWS_DATA_CHANNEL;
        header->type = SYNC_DATA;
        header->last = 0;
        header->acknowledged = 0;
    }
    return packet;
}

static inline void tws_return_packet(LmpConnection *link, ListHead *entry, ListHead *next)
{
    tws_list_join(next, entry->previous);
    tws_list_append(entry, &link->link->received);
    if (controller.tws_rx_state == RX_DRAINED)
        controller.tws_rx_state = RX_RESUMED;
}

#pragma code_seg()

#endif
