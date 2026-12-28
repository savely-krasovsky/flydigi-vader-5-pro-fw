#include "bluetooth/discovery_rx.h"
#include "bluetooth/access_code.h"
#include "bluetooth/discovery.h"
#include "bluetooth/discovery_port.h"
#include "bluetooth/radio_sleep.h"
#include "driver/br23.h"

enum { FIRST_EDGE = 88, HALF_SLOT = 312, BIT_MASK = 1023, PAGE_WINDOW = 46 };

uint16_t discovery_sync_bit(RadioFrame *frame)
{
    uint16_t bit = frame->rx_bit & BIT_MASK;
    if (bit < FIRST_EDGE)
        frame->bit_offset = (bit + HALF_SLOT - FIRST_EDGE) & BIT_MASK;
    else if (bit >= FIRST_EDGE + HALF_SLOT)
        frame->bit_offset = (bit - FIRST_EDGE - HALF_SLOT) & BIT_MASK;
    else
        frame->bit_offset = (bit - FIRST_EDGE) & BIT_MASK;
    return bit;
}

FhsInfo *discovery_read_fhs(FhsInfo *remote, const uint8_t *packet)
{
    RadioPeer *peer = &remote->peer;
    /* The 34-bit parity field leaves the LAP two bits into byte four. */
    peer->parity[0] = packet[0];
    peer->parity[1] = packet[1];
    peer->parity[2] = packet[2];
    peer->parity[3] = packet[3];
    peer->parity[4] = packet[4] & 3;
    peer->address[0] = packet[4] >> 2;
    peer->address[0] |= packet[5] << 6;
    peer->address[1] = packet[5] >> 2;
    peer->address[1] |= packet[6] << 6;
    peer->address[2] = packet[6] >> 2;
    peer->address[2] |= packet[7] << 6;
    remote->extended = (packet[7] >> 2) & 1;
    remote->repetition = (packet[7] >> 4) & 3;
    peer->address[3] = packet[8];
    peer->address[4] = packet[9];
    peer->address[5] = packet[10];
    peer->device_class = packet[11];
    peer->device_class |= packet[12] << 8;
    peer->device_class |= packet[13] << 16;
    remote->lt_address = packet[14] & 7;
    peer->clock = packet[14] >> 3;
    peer->clock |= packet[15] << 5;
    peer->clock |= packet[16] << 13;
    peer->clock |= (packet[17] & 31) << 21;
    peer->clock <<= 1;
    return remote;
}

void discovery_accept_page(void)
{
    RadioFrame *frame = page_scan->frame;
    frame->rx_toggle = 0;
    frame->rx_status_low |= 128;
    frame->rx_status_high |= 128;
    BT_RX_WINDOW = PAGE_WINDOW;
    frame->window = BT_RX_WINDOW + 20;
    int delta = (int)(frame->rx_bit & BIT_MASK) - 68 - ((frame->window >> 1) & 2047);
    frame->bit_offset = (delta < 0 ? delta + BT_SLOT_US : delta) & BIT_MASK;
    if (delta < 0 && page_scan->rx_bit >= FIRST_EDGE)
        radio_set_offset(frame, ++page_scan->remote.peer.clock_offset);
    page_scan->bit_offset = delta;

    unsigned bank = frame->tx_toggle & 1;
    page_scan->substate++;
    radio_set_format(frame, page_scan->train, 3);
    frame->link_control[bank] = 0x4010;
    frame->tx_header[bank] = 2;
    discovery_alarm(50);
}
