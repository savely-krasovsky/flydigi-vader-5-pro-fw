#ifndef SI_LE_CONTROL_H
#define SI_LE_CONTROL_H

#include "bluetooth/le_link.h"
#include <stdint.h>

typedef enum {
    LE_SET_IV,
    LE_SET_KEY,
    LE_SET_LOCAL,
    LE_SET_PEER,
    LE_SET_INSTANT,
    LE_SET_WINDOW,
    LE_ENTER_CONNECTION,
    LE_UPDATE_CONNECTION,
    LE_SET_CHANNELS,
    LE_SET_FILTER_ADDRESS,
    LE_TX_ENCRYPTION,
    LE_RX_ENCRYPTION,
    LE_SET_PRIVACY,
    LE_REPLACE_ADDRESS = 13,
    LE_ACCEPT_REQUEST,
    LE_SET_TX_LENGTH = 15,
    LE_SET_RX_LENGTH,
    LE_BLOCK_DATA = 17,
    LE_BLOCK_CONTROL,
    LE_RX_EMPTY,
    LE_SET_RF_DEBUG,
    LE_LOAD_ADV_DATA,
    LE_LOAD_SCAN_RESPONSE,
    LE_SET_HOLD
} LeControl;

extern LeRadio *le_current_radio;

void le_control(LeSlot *slot, LeControl command, ...);
void le_peer_address(LeRadio *radio, unsigned kind, const uint8_t address[6]);
void le_set_period(LeSlot *slot, int duration, unsigned enable);
void le_set_hop(LeSlot *slot, unsigned hop);
void le_set_offset(LeSlot *slot, unsigned slots);
void le_schedule_wrap(unsigned clock, unsigned bits, LeSlot *slot, const LeParameters *parameters);

void le_set_interval(LeSlot *slot, unsigned interval);

#endif
