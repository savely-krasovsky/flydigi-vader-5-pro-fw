#include "sdk/btctrler/lmp_name.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_receive.h"
#include "kernel/assert.h"

void lmp_request_name(LmpConnection *connection)
{
    lmp_request(connection, "11", LMP_NAME_REQUEST, 0);
}

static void handle_name_reply(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    switch (connection->step) {
        case SEND_FEATURES:
            lmp_request_features(connection);
            connection->step = WAIT_FEATURES;
            break;
        case WAIT_FEATURES:
            if (opcode != LMP_FEATURES_RESPONSE)
                break;
            /* fall through */
        case SEND_EXTENDED_FEATURES:
            lmp_request_extended_features(connection);
            connection->step = WAIT_EXTENDED_FEATURES;
            break;
        case WAIT_EXTENDED_FEATURES:
            if (extended != LMP_EXT_FEATURES_RESPONSE)
                break;
            /* fall through */
        case SEND_NAME_REQUEST:
            lmp_request_name(connection);
            connection->step = WAIT_NAME_RESPONSE;
            break;
        case WAIT_NAME_RESPONSE:
            if (opcode != LMP_NAME_RESPONSE || connection->remote_name)
                break;
            /* fall through */
        case NAME_QUERY_DONE:
            lmp_detach(connection, HCI_REMOTE_USER_TERMINATED);
            connection->step = LMP_IDLE;
            break;
        default:
            break;
    }
}

int lmp_query_name(LmpConnection *connection, ReceivePacket *packet, const uint32_t *command)
{
    (void)command;
    uint8_t opcode = 0, extended = 0, reason = 0;
    if (packet)
        lmp_decode(connection, packet, &opcode, &extended, &reason);
    BR23_ASSERT(!connection->stage);
    handle_name_reply(connection, opcode, extended);
    return 0;
}
