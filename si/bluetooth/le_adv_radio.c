#include "bluetooth/le_adv_radio.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_rx.h"
#include "bluetooth/le_sleep.h"
#include "bluetooth/le_timing.h"
#include "bluetooth/le_tx.h"
#include "bluetooth/radio_sleep.h"
#include <string.h>

enum { ADDRESS_SIZE = 6, TX_RANDOM = 1 << 6, RX_RANDOM = 1 << 7 };

static void advertising_header(const LeRadio *radio, LePacket *packet, unsigned type,
                               unsigned length)
{
    packet->header = (packet->header & ~0x7f) | type | (radio->local.kind & 1 ? TX_RANDOM : 0);
    packet->length = ADDRESS_SIZE + length;
    memcpy(packet->payload, radio->local.address, ADDRESS_SIZE);
}

void le_adv_packet(const LeRadio *radio, LePacket *packet, unsigned type, unsigned length,
                   const uint8_t *data)
{
    switch (type) {
        case ADV_IND:
        case ADV_NONCONN_IND:
        case ADV_SCAN_IND:
            advertising_header(radio, packet, type, length);
            memcpy(packet->payload + ADDRESS_SIZE, data, length);
            break;
        case ADV_DIRECT_IND:
            advertising_header(radio, packet, type, ADDRESS_SIZE);
            packet->header = (packet->header & ~RX_RANDOM) | (radio->peer.kind & 1 ? RX_RANDOM : 0);
            memcpy(packet->payload + ADDRESS_SIZE, radio->peer.address, ADDRESS_SIZE);
            break;
    }
}

int le_adv_start(LeSlot *slot, const LeAdvSchedule *schedule)
{
    enum {
        ADVERTISING_MODE = 2,
        ADV_PRIORITY = 26,
        ADDRESS_AND_DATA = 37,
        NO_BUFFER = -2,
        INSTANT = 5,
        OFFSET = 4,
        LATENCY = 9
    };
    LeRadio *radio = slot->radio;
    LeFrame *frame = &radio->frame;
    le_set_priority(radio, ADV_PRIORITY);
    le_advertising_access(frame);
    le_set_window(radio, 50, 50);
    le_set_period(slot, schedule->interval * BT_SLOT_US, 1);
    le_set_mode(slot, ADVERTISING_MODE, 0, 0);
    le_set_filter(slot->radio, schedule->filter);
    frame->adv_index = (schedule->spacing * BT_SLOT_US) | schedule->count << 14;
    if (schedule->type != ADV_NONCONN_IND && schedule->interval >= 11)
        le_adv_timeout(slot);
    le_set_adv_channels(slot, schedule->channels);

    radio->rx[0] = le_rx_alloc(LE_RX_CAPACITY);
    radio->rx[1] = le_rx_alloc(LE_RX_CAPACITY);
    if (!radio->rx[1] || !radio->rx[0])
        return NO_BUFFER;
    le_prepare_rx(slot->radio, radio->rx[0], 0);
    le_prepare_rx(slot->radio, radio->rx[1], 1);

    radio->tx[0] = le_tx_alloc(ADDRESS_AND_DATA);
    radio->tx[1] = le_tx_alloc(ADDRESS_AND_DATA);
    if (!radio->tx[1] || !radio->tx[0])
        return NO_BUFFER;
    le_adv_packet(radio, radio->tx[0], schedule->type, radio->adv_length, radio->adv_data);
    LePacket *response = radio->tx[1];
    if (schedule->type == ADV_DIRECT_IND) {
        le_adv_packet(radio, response, ADV_DIRECT_IND, radio->adv_length, radio->adv_data);
    } else {
        advertising_header(radio, response, SCAN_RSP, radio->scan_length);
        memcpy(response->payload + ADDRESS_SIZE, radio->scan_response, radio->scan_length);
    }
    le_prepare_tx(slot, radio->tx[0], 0);
    le_prepare_tx(slot, radio->tx[1], 1);
    frame->options &= ~16;
    le_register_power(slot);
    le_anchor_write(slot, INSTANT, 0);
    le_anchor_write(slot, OFFSET, 0x7ff);
    le_anchor_write(slot, LATENCY, 16);
    le_enable(slot, 1);
    frame->format |= 4;
    return 0;
}
