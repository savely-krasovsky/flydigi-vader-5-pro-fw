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

/* The largest key and length that the header can hold. */
enum { RECORD_FIELD_MAX = 0xfff };

_Static_assert(sizeof(RecordHeader) == 4, "configuration record header");

/* VM reads the same format into a byte buffer. The key and the length
 * share the third byte, with the low four length bits in its high nibble. */
enum {
    VM_HEADER_CRC,
    VM_HEADER_KEY_LOW,
    VM_HEADER_KEY_LENGTH,
    VM_HEADER_LENGTH_HIGH,
    VM_HEADER_BYTES
};
typedef uint8_t VmHeader[VM_HEADER_BYTES];

_Static_assert(sizeof(VmHeader) == sizeof(RecordHeader) && _Alignof(VmHeader) == 1,
               "byte-addressable VM header");

static inline uint16_t vm_header_length(const VmHeader header)
{
    return ((uint16_t)header[VM_HEADER_LENGTH_HIGH] << 8 | header[VM_HEADER_KEY_LENGTH]) >> 4;
}

static inline unsigned vm_header_key(const VmHeader header)
{
    return ((uint16_t)header[VM_HEADER_KEY_LENGTH] << 8 | header[VM_HEADER_KEY_LOW]) &
           RECORD_FIELD_MAX;
}

#endif
