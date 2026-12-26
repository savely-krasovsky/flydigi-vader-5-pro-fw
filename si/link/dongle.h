#ifndef SI_DONGLE_H
#define SI_DONGLE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t prefix[4];
    char model[11];
    uint8_t revision;
} ProductInfo;

typedef struct {
    uint8_t length, type;
    char text[19];
} AdvertisedName;

_Static_assert(sizeof(ProductInfo) == 16 && offsetof(ProductInfo, revision) == 15,
               "product information");
_Static_assert(sizeof(AdvertisedName) == 21, "GAP complete local name");

void dongle_identify(void);
void dongle_restore(void);

#endif
