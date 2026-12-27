#ifndef SI_BLUETOOTH_ACL_REPLY_H
#define SI_BLUETOOTH_ACL_REPLY_H

#include "bluetooth/att_packet.h"
#include "bluetooth/channels.h"
#include "bluetooth/smp.h"
#include "profile/report.h"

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

/* The dispatcher borrows each object for one inbound ACL frame.
 * Classic signaling and SDP share their 100-byte workspace with three
 * ATT declaration lists. Large declarations use the primary buffer. */
typedef union {
    SignalPacket signal;
    SearchReply search;
    uint8_t declarations[CLASSIC_REPLY_CAPACITY];
} AclSecondary;

/* One seven-byte slot stages the SMP feature PDU or Main revision.
 * Keep the entire 53-byte declaration template in bounds even though
 * the original 50-byte workspace extends into the transfer slot. */
struct AclPrimary {
    union {
        PairingPacket packet;
        char version[ATT_VERSION_LENGTH];
    };
    uint8_t standard[ATT_TEMPLATE_CAPACITY];
};

/* Main serial replies and the pairing confirmation have disjoint
 * lifetimes at the same address in the dispatcher. */
typedef union {
    uint8_t confirmation[16];
    uint8_t serial[FLASHPLAY_SERIAL_SIZE];
} AclTransfer;

_Static_assert(offsetof(AclPrimary, standard) == 7 && sizeof(AclPrimary) == 60,
               "ACL feature and declaration buffers");
_Static_assert(sizeof(AclSecondary) == CLASSIC_REPLY_CAPACITY && sizeof(AclTransfer) == 16,
               "ACL reply workspaces");

struct AclReplies {
    AclPrimary *primary;
    AclTransfer *transfer;
    uint8_t *history;
    AclSecondary *secondary;
};

#endif
