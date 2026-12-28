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

typedef struct {
    uint8_t length, type;
    char text[19];
} AdvertisedName;

_Static_assert(sizeof(ProductLabel) == 15 && sizeof(ProductInfo) == 16 &&
                   offsetof(ProductInfo, following_type) == sizeof(ProductLabel),
               "product information");
extern const AdvertisedName advertised_name;
_Static_assert(sizeof(AdvertisedName) == 21, "GAP complete local name");

#endif
