#ifndef SI_INQUIRY_DATA_H
#define SI_INQUIRY_DATA_H

#include <stdint.h>

enum { EXTENDED_RESPONSE_SIZE = 256 };

typedef struct {
    uint8_t length, type;
    char name[EXTENDED_RESPONSE_SIZE - 2];
} NameResponse;

typedef struct {
    uint8_t service_length, service_type, hid[2], pnp[2];
    uint8_t name_length, name_type;
    char name[24];
    uint8_t id_length, id_type, source[2], vendor[2], product[2], version[2];
    uint8_t reserved[214];
} DeviceResponse;

_Static_assert(sizeof(NameResponse) == EXTENDED_RESPONSE_SIZE &&
                   sizeof(DeviceResponse) == EXTENDED_RESPONSE_SIZE,
               "extended inquiry data");

#endif
