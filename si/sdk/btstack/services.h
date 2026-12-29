#ifndef SI_BLUETOOTH_SERVICES_H
#define SI_BLUETOOTH_SERVICES_H

#include <stddef.h>
#include <stdint.h>

/* UUIDs as bt_load16 reads them from a request, where they are big endian. */
enum { SDP_ALL = 1, SDP_PNP = 0x0012, SDP_HID = 0x2411 };
enum { SDP_ATTRIBUTE_REPLY = 5, SDP_SEARCH_ATTRIBUTE_REPLY = 7 };
/* A reply that is not the last ends with the offset to go on from, after its size. */
enum { SDP_CONTINUATION_SIZE = 2 };
enum { SDP_IDLE, SDP_FIRST, SDP_CONTINUE, SDP_LAST = 255 };

typedef struct {
    uint8_t transaction[2];
    uint16_t next, offset, length;
} SdpTransfer;

_Static_assert(sizeof(SdpTransfer) == 8 && offsetof(SdpTransfer, length) == 6, "SDP transfer");

#endif
