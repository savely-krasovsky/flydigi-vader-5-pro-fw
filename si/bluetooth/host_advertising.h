#ifndef SI_HOST_ADVERTISING_H
#define SI_HOST_ADVERTISING_H

#include "bluetooth/commands.h"
#include "driver/br23.h"
#include "reconstruction/catalog.h"
#include "reconstruction/ram.h"
#include <string.h>

enum { ADV_INTERVAL = 160, ALL_CHANNELS = 7 };

static inline void advertising_parameters(uint8_t peer[6])
{
    memset(peer, 0, 6);
    hci_command(&catalog.hci_commands[LE_SET_ADV_PARAMETERS], ADV_INTERVAL, ADV_INTERVAL, 0, 0, 0,
                (const uint8_t *)peer, ALL_CHANNELS, 0);
}

static inline void advertising_data(void)
{
    hci_command(&catalog.hci_commands[LE_SET_ADV_DATA], sizeof catalog.host_advertisement,
                sizeof catalog.host_advertisement, catalog.host_advertisement);
}

static inline void scan_response(void)
{
    /* The ROM transfer runs even for an in-place name. HCI samples
     * the length again after the call. */
    if (!controller.name_size) {
        controller.name_size = sizeof catalog.fallback_name;
        rom_copy(&controller.advertisement, catalog.fallback_name, controller.name_size);
    } else {
        rom_copy(&controller.advertisement, &controller.advertisement, controller.name_size);
    }
    hci_command(&catalog.hci_commands[LE_SET_SCAN_RESPONSE], controller.name_size,
                controller.name_size, (const uint8_t *)&controller.advertisement);
}

#endif
