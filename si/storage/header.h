#ifndef SI_RECORD_HEADER_H
#define SI_RECORD_HEADER_H

#include <stdint.h>

/* Little-endian, followed immediately by the body. Headers in a mapped
 * file can start on odd addresses and must be copied before use. */
typedef struct {
    uint32_t crc : 8;
    uint32_t key : 12;
    uint32_t length : 12;
} RecordHeader;

_Static_assert(sizeof(RecordHeader) == 4, "configuration record header");

#endif
