#ifndef SI_SERVICES_H
#define SI_SERVICES_H

#include <stddef.h>
#include <stdint.h>

/* The outer sequence encloses the HID and Device ID records, each of
 * which includes its own three-byte sequence header. */
enum {
    SDP_SEQUENCE_HEADER = 3,
    SWITCH_HID_SIZE = 382,
    SWITCH_PNP_SIZE = 143,
    XBOX_HID_SIZE = 570,
    XBOX_PNP_SIZE = 133,
};
typedef struct {
    uint8_t switch_records[SDP_SEQUENCE_HEADER + SWITCH_HID_SIZE + SWITCH_PNP_SIZE];
    uint8_t xbox_records[SDP_SEQUENCE_HEADER + XBOX_HID_SIZE + XBOX_PNP_SIZE];
} ClassicServices;

extern const ClassicServices sdp_services;
uint8_t sdp_record_byte(const uint8_t *record, uint16_t offset, unsigned index);

/* The ACL receiver reads the two service UUID octets as a native word. */
enum { SDP_ALL = 1, SDP_PNP = 0x0012, SDP_HID = 0x2411 };
enum { SDP_ATTRIBUTE_REPLY = 5, SDP_SEARCH_ATTRIBUTE_REPLY = 7 };
enum { SDP_IDLE, SDP_FIRST, SDP_CONTINUE, SDP_LAST = 255 };

typedef struct {
    uint8_t transaction[2];
    uint16_t next, offset, length;
} SdpTransfer;

_Static_assert(sizeof(SdpTransfer) == 8 && offsetof(SdpTransfer, length) == 6, "SDP transfer");

/* Called by the ACL receiver for attribute and search-attribute replies. */
void sdp_attributes(unsigned service, uint8_t response);

#endif
