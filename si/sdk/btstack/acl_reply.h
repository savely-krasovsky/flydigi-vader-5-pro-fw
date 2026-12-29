#ifndef SI_BLUETOOTH_ACL_REPLY_H
#define SI_BLUETOOTH_ACL_REPLY_H

#include "include_lib/btstack/att_packet.h"
#include "include_lib/btstack/channels.h"
#include "include_lib/btstack/flashplay.h"
#include "include_lib/btstack/gatt_database.h"
#include "sdk/btstack/smp.h"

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

/* Offsets in a received packet, which has no H4 type. */
enum {
    RX_CODE = offsetof(SignalPacket, code) - 1,
    RX_IDENTIFIER = offsetof(SignalPacket, identifier) - 1,
    RX_SIGNAL_SIZE = offsetof(SignalPacket, size) - 1,
    RX_VALUE = offsetof(SignalPacket, value) - 1
};

typedef struct {
    uint8_t type, handle, flags, acl_size[2], length[2], channel[2];
    uint8_t pdu, transaction[2], parameters[15];
} SearchReply;

_Static_assert(sizeof(SearchReply) == 27 && offsetof(SearchReply, pdu) == 9, "SDP search response");

/* The buffers of one received packet are on the stack of the dispatcher. The
 * ones that are never needed together share their space. */
typedef union {
    SignalPacket signal;
    SearchReply search;
    uint8_t bytes[CLASSIC_REPLY_CAPACITY];
} AclSecondary;

typedef union {
    uint8_t confirmation[16];
    uint8_t serial[FLASHPLAY_SERIAL_SIZE];
} AclTransfer;

typedef struct {
    uint8_t reserved[3];
    union {
        PairingPacket packet;
        char version[ATT_VERSION_LENGTH];
    };
} AclScratch;

/* A short reply and an AclTransfer after it. The longest replies run into the
 * transfer, which their requests do not use. */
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
