#ifndef SI_BLUETOOTH_CLASSIC_TEMPLATES_H
#define SI_BLUETOOTH_CLASSIC_TEMPLATES_H

#include <stdint.h>

extern const uint8_t rfcomm_channel[2];
extern const uint8_t hid_handle[14];
extern const uint8_t pnp_handle[14];
extern const uint8_t disconnect_response[17];
extern const uint8_t both_handles[18];
extern const uint8_t empty_search[19];
extern const uint8_t empty_attributes[20];
extern const uint8_t configure_request[21];
extern const uint8_t connect_response[21];
extern const uint8_t feature_response[21];
extern const uint8_t configure_response[23];
extern const uint8_t fixed_response[25];

#endif
