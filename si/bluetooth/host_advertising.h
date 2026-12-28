#ifndef SI_HOST_ADVERTISING_H
#define SI_HOST_ADVERTISING_H

#include "bluetooth/commands.h"
#include "bluetooth/host_init.h"
#include "bluetooth/le_session.h"
#include "driver/br23.h"
#include <string.h>

enum { ADV_INTERVAL = 160, ALL_CHANNELS = 7 };

static inline void advertising_parameters(uint8_t peer[6])
{
    memset(peer, 0, 6);
    hci_command(&hci_commands[LE_SET_ADV_PARAMETERS], ADV_INTERVAL, ADV_INTERVAL, 0, 0, 0,
                (const uint8_t *)peer, ALL_CHANNELS, 0);
}

static inline void advertising_data(void)
{
    hci_command(&hci_commands[LE_SET_ADV_DATA], sizeof host_advertisement,
                sizeof host_advertisement, host_advertisement);
}

static inline void scan_response(void)
{
    /* The ROM transfer runs even for an in-place name. HCI samples
     * the length again after the call. */
    if (!le_session.name_size) {
        le_session.name_size = sizeof fallback_name;
        rom_copy(&le_session.advertisement, fallback_name, le_session.name_size);
    } else {
        rom_copy(&le_session.advertisement, &le_session.advertisement, le_session.name_size);
    }
    hci_command(&hci_commands[LE_SET_SCAN_RESPONSE], le_session.name_size, le_session.name_size,
                (const uint8_t *)&le_session.advertisement);
}

#endif
