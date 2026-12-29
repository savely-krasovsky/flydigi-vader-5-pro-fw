#include "sdk/btctrler/lmp_extended.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/format.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/lmp_reply.h"
#include "sdk/btctrler/lmp_voice.h"
#include "sdk/btctrler/radio_frame.h"
#include "sdk/btctrler/transport.h"
#include "kernel/fault.h"
#include <string.h>

static const char remote_page_fields[] = "AC008";

/* Both feature PDUs carry the page, the highest page and the mask. */
enum { FEATURE_PAGE = 0, FEATURE_MASK = 2, FEATURE_BYTES = 8 };

static void features_request(LmpConnection *connection, const uint8_t *payload)
{
    unsigned page = payload[FEATURE_PAGE];
    uint8_t *features =
        page ? connection->extended_features + (page - 1) * FEATURE_BYTES : connection->features;
    memcpy(features, payload + FEATURE_MASK, FEATURE_BYTES);
    /* Choose the local reply page after the remote features have
     * been published, using the packet as it stands now. */
    page = payload[FEATURE_PAGE];
    lmp_response(connection, extended_fields, LMP_ESCAPE_EXTENDED, LMP_EXT_FEATURES_RESPONSE, page,
                 LAST_FEATURE_PAGE, hci_info.features[page]);
}

static void features_response(LmpConnection *connection, const uint8_t *payload)
{
    if (!payload[FEATURE_PAGE])
        return;
    memcpy(connection->extended_features + (payload[FEATURE_PAGE] - 1) * FEATURE_BYTES,
           payload + FEATURE_MASK, FEATURE_BYTES);
    if (!(connection->state & CONNECTING))
        lmp_emit_event(HCI_EVENT_REMOTE_HOST_FEATURES, remote_page_fields,
                       connection->link->address, connection->extended_features);
}

/* reply holds the escape opcode, the number of the request and the reason. */
static void extended_rejected(LmpConnection *connection, const uint8_t *reply)
{
    if (reply[1] == LMP_EXT_ESCO_REQUEST)
        lmp_esco_close(connection, reply[2]);
    else if (reply[1] == LMP_EXT_PACKET_TABLE)
        radio_acl_enable(connection->link);
    else if (reply[1] == LMP_EXT_IO_REQUEST && reply[2])
        lmp_authentication_complete(connection->handle, reply[2]);
}

static void io_request(LmpConnection *connection, const uint8_t *payload)
{
    connection->pairing = lmp_malloc(sizeof *connection->pairing);
    if (!connection->pairing)
        cpu_assert_debug();
    connection->pairing->state |= PAIRING_REMOTE;
    lmp_receive_capability(connection, payload);
    lmp_emit_event(HCI_EVENT_IO_CAPABILITY_REQUEST, address_fields, connection->link->address);
}

void lmp_extended_command(LmpConnection *connection, uint8_t opcode, const uint8_t *payload,
                          uint8_t *reason)
{
    switch (opcode) {
        case LMP_EXT_ACCEPTED:
            *reason = payload[1];
            if (payload[1] == LMP_EXT_PACKET_TABLE) {
                radio_frame_edr(connection->link->frame, true);
                radio_acl_enable(connection->link);
            }
            break;
        case LMP_EXT_REJECTED:
            *reason = payload[1];
            extended_rejected(connection, payload);
            break;
        case LMP_EXT_FEATURES_REQUEST:
            features_request(connection, payload);
            break;
        case LMP_EXT_FEATURES_RESPONSE:
            features_response(connection, payload);
            break;
        case LMP_EXT_PACKET_TABLE:
            if (payload[0])
                lmp_response(connection, "1111", LMP_ESCAPE_EXTENDED, LMP_EXT_ACCEPTED,
                             LMP_ESCAPE_EXTENDED >> 1, LMP_EXT_PACKET_TABLE);
            else
                lmp_reject_extended(connection, LMP_EXT_PACKET_TABLE, HCI_INVALID_LMP_PARAMETERS);
            break;
        case LMP_EXT_ESCO_REQUEST:
            lmp_receive_esco(connection, payload);
            break;
        case LMP_EXT_PAUSE_ENCRYPTION:
            lmp_receive_pause(connection);
            break;
        case LMP_EXT_RESUME_ENCRYPTION:
            lmp_receive_resume(connection);
            break;
        case LMP_EXT_IO_REQUEST:
            io_request(connection, payload);
            break;
        case LMP_EXT_REMOVE_ESCO:
        case LMP_EXT_CLASSIFICATION_REQUEST:
        case LMP_EXT_SNIFF_SUBRATING:
        case LMP_EXT_IO_RESPONSE:
        case LMP_EXT_KEYPRESS:
        case LMP_EXT_POWER_REQUEST:
        case LMP_EXT_POWER_RESPONSE:
            /* The role machines answer those that need an answer. */
            break;
        default:
            lmp_reject_extended(connection, opcode, HCI_UNSUPPORTED_REMOTE_FEATURE);
            break;
    }
}
