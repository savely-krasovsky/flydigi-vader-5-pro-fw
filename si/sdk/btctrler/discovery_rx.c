#include "sdk/btctrler/discovery_rx.h"
#include "sdk/btctrler/access_code.h"
#include "sdk/btctrler/discovery.h"
#include "sdk/btctrler/discovery_port.h"
#include "sdk/btctrler/exchange.h"
#include "sdk/btctrler/fhs.h"
#include "sdk/btctrler/radio_sleep.h"
#include "driver/br23.h"

enum { ACCEPT_SLOTS = 50 };

uint16_t discovery_sync_bit(RadioFrame *frame)
{
    uint16_t bit = frame->rx_bit & FRAME_BIT_MASK;
    if (bit < SEARCH_EDGE_US)
        frame->bit_offset = (bit + HALF_SLOT_US - SEARCH_EDGE_US) & FRAME_BIT_MASK;
    else if (bit >= SEARCH_EDGE_US + HALF_SLOT_US)
        frame->bit_offset = (bit - SEARCH_EDGE_US - HALF_SLOT_US) & FRAME_BIT_MASK;
    else
        frame->bit_offset = (bit - SEARCH_EDGE_US) & FRAME_BIT_MASK;
    return bit;
}

FhsInfo *discovery_read_fhs(FhsInfo *remote, const uint8_t *packet)
{
    const FhsPayload *fhs = (const FhsPayload *)packet;
    RadioPeer *peer = &remote->peer;
    peer->parity[0] = fhs->parity[0];
    peer->parity[1] = fhs->parity[1];
    peer->parity[2] = fhs->parity[2];
    peer->parity[3] = fhs->parity[3];
    /* The parity has 34 bits, so the LAP begins at bit 2 of an octet. */
    peer->parity[4] = fhs->parity_lap & 3;
    peer->address[0] = fhs->parity_lap >> 2;
    peer->address[0] |= fhs->lap[0] << 6;
    peer->address[1] = fhs->lap[0] >> 2;
    peer->address[1] |= fhs->lap[1] << 6;
    peer->address[2] = fhs->lap[1] >> 2;
    peer->address[2] |= fhs->lap_scan << 6;
    remote->extended = (fhs->lap_scan >> FHS_EXTENDED_SHIFT) & 1;
    remote->repetition = (fhs->lap_scan >> FHS_REPETITION_SHIFT) & 3;
    peer->address[3] = fhs->upper_address[0];
    peer->address[4] = fhs->upper_address[1];
    peer->address[5] = fhs->upper_address[2];
    peer->device_class = fhs->device_class[0];
    peer->device_class |= fhs->device_class[1] << 8;
    peer->device_class |= fhs->device_class[2] << 16;
    remote->lt_address = fhs->lt_address_clock & FRAME_LT_ADDRESS;
    peer->clock = fhs->lt_address_clock >> 3;
    peer->clock |= fhs->clock[0] << 5;
    peer->clock |= fhs->clock[1] << 13;
    peer->clock |= (fhs->clock[2] & 31) << 21;
    peer->clock <<= 1;
    return remote;
}

void discovery_accept_page(void)
{
    RadioFrame *frame = page_scan->frame;
    frame->rx_toggle = 0;
    frame->rx_status_low |= FRAME_STATUS_BIT_7;
    frame->rx_status_high |= FRAME_STATUS_BIT_7;
    BT_RX_WINDOW = LINK_WINDOW_US;
    frame->window = BT_RX_WINDOW + WINDOW_MARGIN_US;
    int delta = radio_sync_error(frame);
    frame->bit_offset = (delta < 0 ? delta + BT_SLOT_US : delta) & FRAME_BIT_MASK;
    if (delta < 0 && page_scan->rx_bit >= SEARCH_EDGE_US)
        radio_set_offset(frame, (int32_t)++page_scan->remote.peer.clock_offset);
    page_scan->bit_offset = (int16_t)delta;

    unsigned bank = frame->tx_toggle & 1;
    page_scan->substate++;
    radio_set_format(frame, page_scan->train, FRAME_SLAVE);
    frame->link_control[bank] = FRAME_ENABLE | FRAME_CONTROL_BIT_4;
    frame->tx_header[bank] = FRAME_HEADER_EMPTY;
    discovery_alarm(ACCEPT_SLOTS);
}
