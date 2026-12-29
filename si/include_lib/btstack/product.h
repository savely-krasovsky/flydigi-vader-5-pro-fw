#ifndef SI_BLUETOOTH_PRODUCT_H
#define SI_BLUETOOTH_PRODUCT_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t prefix[4];
    char model[11];
} ProductLabel;

typedef struct {
    ProductLabel label;
    uint8_t following_type;
} ProductInfo;

_Static_assert(sizeof(ProductLabel) == 15 && sizeof(ProductInfo) == 16 &&
                   offsetof(ProductInfo, following_type) == sizeof(ProductLabel),
               "product information");

/* The application supplies the complete advertising data element. The host
 * copies it at startup independently of the name stored in the VM. */
typedef struct {
    uint8_t length, type;
    char text[19];
} AdvertisedName;

_Static_assert(sizeof(AdvertisedName) == 21, "GAP complete local name");
extern const AdvertisedName advertised_name;
extern const uint8_t fallback_name[13];
extern const uint8_t host_advertisement[22];

/* The host asks for each part of the Classic identity when it sends the
 * corresponding command. The mode can change between commands. */
const uint8_t *classic_local_address(void);
const char *classic_local_name(void);
unsigned classic_device_class(void);
/* The controller takes the first 240 bytes of the extended inquiry response. */
const uint8_t *classic_inquiry_response(void);

/* The application supplies the pairing state for Classic startup and the
 * firmware version of Main for the GATT firmware revision. */
enum { PAIRING_INITIAL = 3 };
uint8_t board_pairing(void);
uint16_t main_version(void);

#endif
