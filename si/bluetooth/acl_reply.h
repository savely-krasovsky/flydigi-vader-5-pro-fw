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

static inline __attribute__((always_inline)) void copy_channel(uint8_t destination[2],
                                                               const void *channel)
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

/* Main serial replies and the pairing confirmation have disjoint
 * lifetimes at the same address in the dispatcher. */
typedef union {
    uint8_t confirmation[16];
    uint8_t serial[FLASHPLAY_SERIAL_SIZE];
} AclTransfer;

/* The host leaves the first three bytes at the bottom of the frame
 * alone. Pairing packets and version text never overlap in time. */
typedef struct {
    uint8_t reserved[3];
    union {
        PairingPacket packet;
        char version[ATT_VERSION_LENGTH];
    };
} AclScratch;

/* One byte array covers the short H4 reply, a 16-byte transfer slot,
 * and the two unused octets before the history buffer. The three
 * longest declarations can borrow the first three transfer octets
 * because these requests never send a transfer in the same frame. */
typedef uint8_t AclMain[SHORT_REPLY + sizeof(AclTransfer) + 2];
struct AclPrimary {
    AclScratch *scratch;
    AclMain *main;
};

_Static_assert(offsetof(AclScratch, packet) == 3 && sizeof(AclScratch) == 10 &&
                   sizeof(AclScratch) + SHORT_REPLY == 60 &&
                   sizeof(AclScratch) + sizeof(AclMain) == 78 &&
                   ATT_TEMPLATE_CAPACITY <= SHORT_REPLY + sizeof(AclTransfer),
               "ACL features, short reply and transfer slots");
_Static_assert(sizeof(AclSecondary) == CLASSIC_REPLY_CAPACITY && sizeof(AclTransfer) == 16,
               "ACL reply workspaces");

struct AclReplies {
    AclPrimary *primary;
    uint8_t *history;
    AclSecondary *secondary;
};

#endif
