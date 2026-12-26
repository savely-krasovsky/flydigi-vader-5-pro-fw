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

/* VM reads the same format into a byte buffer. The key and the length
 * share the third byte, with the low four length bits in its high nibble. */
typedef struct {
    uint8_t crc, key_low, key_length, length_high;
} VmHeader;

_Static_assert(sizeof(VmHeader) == sizeof(RecordHeader) && _Alignof(VmHeader) == 1,
               "byte-addressable VM header");

static inline uint16_t vm_header_length(const VmHeader *header)
{
    return ((uint16_t)header->length_high << 8 | header->key_length) >> 4;
}

#endif
