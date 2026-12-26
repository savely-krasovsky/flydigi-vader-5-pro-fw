#ifndef SI_SERVICES_H
#define SI_SERVICES_H

#include <stddef.h>
#include <stdint.h>

extern const uint8_t switch_services[];
extern const uint8_t xbox_services[];

/* The ACL receiver reads the two service UUID octets as a native word. */
enum { SDP_ALL = 1, SDP_PNP = 0x0012, SDP_HID = 0x2411 };
enum { SDP_ATTRIBUTE_REPLY = 5, SDP_SEARCH_ATTRIBUTE_REPLY = 7 };
enum { SDP_IDLE, SDP_FIRST, SDP_CONTINUE, SDP_LAST = 255 };

typedef struct {
    uint8_t transaction[2];
    uint16_t next, offset, length;
} SdpTransfer;

_Static_assert(sizeof(SdpTransfer) == 8 && offsetof(SdpTransfer, length) == 6, "SDP transfer");

void sdp_attributes(unsigned service, uint8_t response);

#endif
