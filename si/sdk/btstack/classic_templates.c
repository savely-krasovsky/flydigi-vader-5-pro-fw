#include "btstack/classic_templates.h"
#include "btstack/acl_reply.h"
#include "btstack/services.h"

/* The low byte of the only connection handle. */
enum { ACL_HANDLE = 0x32 };

#define SIGNAL(code, id, size)                                                                     \
    HCI_ACL_DATA_PACKET, ACL_HANDLE, HCI_ACL_FIRST, (size) + 8, 0, (size) + 4, 0,                  \
        SIGNALING_CHANNEL, 0, code, id, size, 0

/* RFCOMM has no negotiated CID. The host reads a zero word from
 * the same table as the configuration request. */
const uint8_t rfcomm_channel[2] = {0, 0};
const uint8_t configure_request[] = {
    SIGNAL(SIGNAL_CONFIGURE_REQUEST, 1, 8), 64, 0, 0, 0, 1, 2, 48, 0};
const uint8_t connect_response[] = {
    SIGNAL(SIGNAL_CONNECTION_RESPONSE, 1, 8), 64, 0, 65, 0, 0, 0, 0, 0};
const uint8_t feature_response[] = {
    SIGNAL(SIGNAL_INFORMATION_RESPONSE, 2, 8), 2, 0, 0, 0, 0x80, 2, 0, 0};
const uint8_t configure_response[] = {
    SIGNAL(SIGNAL_CONFIGURE_RESPONSE, 1, 10), 64, 0, 0, 0, 0, 0, 1, 2, 0xa0, 2};
const uint8_t fixed_response[] = {
    SIGNAL(SIGNAL_INFORMATION_RESPONSE, 2, 12), 3, 0, 0, 0, 6, 0, 0, 0, 0, 0, 0, 0};
const uint8_t disconnect_response[] = {SIGNAL(SIGNAL_DISCONNECT_RESPONSE, 1, 4), 71, 0, 70, 0};

/* Two record handles, HID followed by device identification. The
 * two-record reply advertises 17 parameter bytes and carries 13. */
#define RECORD(n)                                 0, 1, 0, n
#define SEARCH_HEADER(transaction, count, length) 3, 0, transaction, 0, length, 0, count, 0, count
const uint8_t both_handles[] = {SEARCH_HEADER(0, 2, 17), RECORD(0), RECORD(1), 0};
const uint8_t hid_handle[] = {SEARCH_HEADER(0, 1, 9), RECORD(0), 0};
const uint8_t pnp_handle[] = {SEARCH_HEADER(19, 1, 9), RECORD(1), 0};
const uint8_t empty_search[] = {
    HCI_ACL_DATA_PACKET, ACL_HANDLE, HCI_ACL_FIRST, 14, 0, 10, 0, 70, 0, SEARCH_HEADER(0, 0, 5), 0};
const uint8_t empty_attributes[] = {HCI_ACL_DATA_PACKET,
                                    ACL_HANDLE,
                                    HCI_ACL_FIRST,
                                    15,
                                    0,
                                    11,
                                    0,
                                    67,
                                    0,
                                    SDP_SEARCH_ATTRIBUTE_REPLY,
                                    0,
                                    0,
                                    0,
                                    6,
                                    0,
                                    3,
                                    0x36,
                                    0,
                                    0,
                                    0};

_Static_assert(sizeof fixed_response == sizeof(SignalPacket) &&
                   sizeof pnp_handle == sizeof hid_handle &&
                   offsetof(SearchReply, pdu) + sizeof both_handles == sizeof(SearchReply),
               "Largest Classic inline replies");
