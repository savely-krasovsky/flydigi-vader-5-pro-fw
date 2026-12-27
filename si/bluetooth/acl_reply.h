#ifndef SI_BLUETOOTH_ACL_REPLY_H
#define SI_BLUETOOTH_ACL_REPLY_H

#include "bluetooth/att_packet.h"
#include "bluetooth/channels.h"

enum { SIGNALING_CHANNEL = 1, PSM_RFCOMM = 3 };
enum {
    SIGNAL_CONNECTION_REQUEST = 2,
    SIGNAL_CONNECTION_RESPONSE,
    SIGNAL_CONFIGURE_REQUEST,
    SIGNAL_CONFIGURE_RESPONSE,
    SIGNAL_DISCONNECT_REQUEST,
    SIGNAL_DISCONNECT_RESPONSE,
    SIGNAL_ECHO_REQUEST,
    SIGNAL_INFORMATION_REQUEST = 10,
    SIGNAL_INFORMATION_RESPONSE
};

static inline void copy_channel(uint8_t destination[2], const void *channel)
{
    const uint8_t *bytes = channel;
    destination[0] = bytes[0];
    destination[1] = bytes[1];
}

struct SignalPacket {
    uint8_t type, handle, flags, acl_size[2], length[2], channel[2];
    uint8_t code, identifier, size[2];
    union {
        uint8_t value[12];
        struct {
            uint8_t destination[2], flags[2], type, length, mtu[2];
        } configure;
    };
};

_Static_assert(sizeof(SignalPacket) == 25 && offsetof(SignalPacket, value) == 13 &&
                   offsetof(SignalPacket, configure.mtu) == 19,
               "H4 signaling packet");

typedef struct {
    uint8_t type, handle, flags, acl_size[2], length[2], channel[2];
    uint8_t pdu, transaction[2], parameters[15];
} SearchReply;

_Static_assert(sizeof(SearchReply) == 27 && offsetof(SearchReply, pdu) == 9, "SDP search response");

/* The host dispatches one inbound ACL packet at a time. The second
 * buffer holds either a Classic signaling or SDP response, or one of
 * the short ATT declaration lists. Long reads have their own storage. */
struct AclReplies {
    uint8_t standard[ATT_TEMPLATE_CAPACITY];
    union {
        SignalPacket signal;
        SearchReply search;
        uint8_t declarations[ATT_VALUE + 1 + 3 * 7];
    };
    uint8_t value[ATT_READ_CAPACITY];
};

#endif
