#ifndef SI_BLUETOOTH_PRODUCT_H
#define SI_BLUETOOTH_PRODUCT_H

#include <stddef.h>
#include <stdint.h>

/* The host's RAM slot for a complete GAP name. A shorter name uses
 * the same slot with its own length. */
typedef struct {
    uint8_t length, type;
    char text[19];
} AdvertisedName;

_Static_assert(sizeof(AdvertisedName) == 21, "GAP complete local name");

/* The application supplies the advertising payload and the two complete
 * data elements used for the scan response. Sizes include the length byte. */
typedef struct {
    const uint8_t *data, *name, *fallback;
    uint8_t data_size, name_size, fallback_size;
} LeAdvertising;

extern const LeAdvertising le_advertising;

void le_derive_address(uint8_t address[6], const uint8_t classic[6]);

/* The host asks for each part of the Classic identity when it sends the
 * corresponding command. The mode can change between commands. */
const uint8_t *classic_local_address(void);
const char *classic_local_name(void);
unsigned classic_device_class(void);
/* The controller takes the first 240 bytes of the extended inquiry response. */
const uint8_t *classic_inquiry_response(void);

#endif
