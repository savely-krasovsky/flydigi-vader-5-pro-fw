#include "sdk/btctrler/le_adv_radio.h"
#include "sdk/btctrler/le_control.h"
#include "sdk/btctrler/le_rx.h"
#include "sdk/btctrler/le_sleep.h"
#include "sdk/btctrler/le_submit.h"
#include "sdk/btctrler/le_timing.h"
#include "sdk/btctrler/radio_sleep.h"
#include <string.h>

enum { ADDRESS_SIZE = 6 };

void le_adv_packet(const LeRadio *radio, LePacket *packet, uint8_t type, uint8_t length,
                   const uint8_t *data)
{
    switch (type) {
        case ADV_IND:
        case ADV_NONCONN_IND:
        case ADV_SCAN_IND:
            packet->type = type;
            packet->llid = 0;
            packet->length = ADDRESS_SIZE + length;
            packet->tx_random = radio->local.kind;
            memcpy(packet->payload, radio->local.address, ADDRESS_SIZE);
            memcpy(packet->payload + ADDRESS_SIZE, data, length);
            break;
        case ADV_DIRECT_IND:
            packet->type = ADV_DIRECT_IND;
            packet->llid = 0;
            packet->length = ADDRESS_SIZE * 2;
            packet->tx_random = radio->local.kind;
            memcpy(packet->payload, radio->local.address, ADDRESS_SIZE);
            packet->rx_random = radio->peer.kind;
            memcpy(packet->payload + ADDRESS_SIZE, radio->peer.address, ADDRESS_SIZE);
            break;
        default:
            break;
    }
}

int le_adv_start(LeSlot *slot, const LeAdvSchedule *schedule)
{
    enum { ADDRESS_AND_DATA = ADDRESS_SIZE + 31, NO_BUFFER = -2 };
    enum { WINDOW_US = 50, LEAD_US = 50 };
    LeRadio *radio = slot->radio;
    LeFrame *frame = &radio->frame;
    le_set_priority(radio, LE_PRIORITY_ADVERTISING);
    le_advertising_access(frame);
    le_set_window(radio, LEAD_US, WINDOW_US);
    le_set_period(slot, schedule->interval * BT_SLOT_US, 1);
    le_set_mode(slot, LE_ADVERTISING, 0, 0);
    uint8_t policy = schedule->filter;
    le_set_filter(slot->radio, policy);
    frame->adv_index = (schedule->spacing * BT_SLOT_US) | schedule->count << LE_ADV_COUNT_SHIFT;
    if (schedule->type != ADV_NONCONN_IND && schedule->interval >= 11)
        le_adv_timeout(slot);
    le_set_adv_channels(slot, schedule->channels);

    radio->rx[0] = le_rx_alloc(LE_RX_CAPACITY);
    radio->rx[1] = le_rx_alloc(LE_RX_CAPACITY);
    if (!radio->rx[1] || !radio->rx[0])
        return NO_BUFFER;
    struct LeReceive *first = radio->rx[0];
    le_prepare_rx(slot->radio, first, 0);
    struct LeReceive *second = radio->rx[1];
    le_prepare_rx(slot->radio, second, 1);

    radio->tx[0] = le_tx_alloc(ADDRESS_AND_DATA);
    radio->tx[1] = le_tx_alloc(ADDRESS_AND_DATA);
    if (!radio->tx[1] || !radio->tx[0])
        return NO_BUFFER;
    le_adv_packet(radio, radio->tx[0], schedule->type, radio->adv_length, radio->adv_data);
    LePacket *response = radio->tx[1];
    if (schedule->type == ADV_DIRECT_IND) {
        le_adv_packet(radio, response, ADV_DIRECT_IND, radio->adv_length, radio->adv_data);
    } else {
        uint8_t length = radio->scan_length;
        const uint8_t *data = radio->scan_response;
        response->type = SCAN_RSP;
        response->llid = 0;
        response->length = ADDRESS_SIZE + length;
        response->tx_random = radio->local.kind;
        memcpy(response->payload, radio->local.address, ADDRESS_SIZE);
        memcpy(response->payload + ADDRESS_SIZE, data, length);
    }
    le_prepare_tx(slot, radio->tx[0], 0);
    le_prepare_tx(slot, radio->tx[1], 1);
    frame->options &= ~16;
    le_register_power(slot);
    le_anchor_write(slot, ANCHOR_INSTANT, 0);
    le_anchor_write(slot, ANCHOR_OFFSET, 0x7ff);
    le_anchor_write(slot, ANCHOR_LATENCY, 16);
    le_enable(slot, 1);
    frame->format |= 4;
    return 0;
}
