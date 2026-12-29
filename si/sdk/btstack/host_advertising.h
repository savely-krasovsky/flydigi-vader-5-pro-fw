#ifndef SI_HOST_ADVERTISING_H
#define SI_HOST_ADVERTISING_H

#include "include_lib/btctrler/bytes.h"
#include "include_lib/btstack/commands.h"
#include "include_lib/btstack/product.h"
#include "sdk/btstack/le_session.h"
#include "driver/br23.h"
#include <string.h>

/* The interval is in slots, 100 ms. */
enum { ADV_INTERVAL_SLOTS = 160, ALL_CHANNELS = 7 };

static inline void advertising_parameters(uint8_t peer[BT_ADDRESS_BYTES])
{
    memset(peer, 0, BT_ADDRESS_BYTES);
    hci_command(&hci_commands[LE_SET_ADV_PARAMETERS], ADV_INTERVAL_SLOTS, ADV_INTERVAL_SLOTS, 0, 0,
                0, (const uint8_t *)peer, ALL_CHANNELS, 0);
}

static inline void advertising_data(void)
{
    hci_command(&hci_commands[LE_SET_ADV_DATA], le_advertising.data_size, le_advertising.data_size,
                le_advertising.data);
}

static inline void scan_response(void)
{
    /* A name that is there already is copied onto itself. */
    if (!le_session.name_size) {
        le_session.name_size = le_advertising.fallback_size;
        rom_copy(&le_session.advertisement, le_advertising.fallback, le_session.name_size);
    } else {
        rom_copy(&le_session.advertisement, &le_session.advertisement, le_session.name_size);
    }
    hci_command(&hci_commands[LE_SET_SCAN_RESPONSE], le_session.name_size, le_session.name_size,
                (const uint8_t *)&le_session.advertisement);
}

#endif
