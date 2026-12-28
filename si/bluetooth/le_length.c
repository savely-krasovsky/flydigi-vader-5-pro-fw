#include "bluetooth/le_length.h"
#include "bluetooth/commands.h"
#include "bluetooth/le_config.h"
#include "bluetooth/le_control.h"
#include "bluetooth/le_meta.h"

/* The transport reads the two suggestions directly. The connection
 * handler consumes the two limits prepared at startup. */
#pragma data_seg(".ble_ll_data")
uint16_t le_suggested_tx_octets = 0, le_suggested_tx_time = 0;
uint16_t le_initial_tx_octets = 0, le_initial_tx_time = 0;

static uint16_t shorter(uint16_t a, uint16_t b)
{
    return a < b ? a : b;
}

void le_negotiate_length(LeLink *link)
{
    LeDataLength *length = &link->length;
    length->tx = shorter(length->local_tx, length->peer_rx);
    le_control(link->slot, LE_SET_TX_LENGTH, (unsigned)length->tx);
    length->rx = shorter(length->local_rx, length->peer_tx);
    le_control(link->slot, LE_SET_RX_LENGTH, (unsigned)length->rx);
    length->tx_time = shorter(length->local_tx_time, length->peer_rx_time);
    length->rx_time = shorter(length->local_rx_time, length->peer_tx_time);
}

void le_length_changed(LeLink *link)
{
    enum { DATA_LENGTH_CHANGE = 7 };
    const LeDataLength *length = &link->length;
    le_meta_event(DATA_LENGTH_CHANGE, handle_four_words, link->handle, length->tx, length->tx_time,
                  length->rx, length->rx_time);
}
