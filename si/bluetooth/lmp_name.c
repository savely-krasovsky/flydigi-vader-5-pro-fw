/* BR23 keeps the name state machine and its short call to the
 * next-fragment request in the Classic LMP code section. */
#pragma code_seg(".text.classic_lmp_code.name")
#include "bluetooth/lmp_name.h"
#include "bluetooth/lmp_opcode.h"
#include "reconstruction/literals.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/commands.h"
#include "system/assert.h"

void lmp_request_name(LmpConnection *connection)
{
    lmp_request(connection, literals.opcode_reason, LMP_NAME_REQUEST, 0);
}

static void handle_name_reply(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    enum {
        START = 1,
        FEATURES,
        EXTENDED_REQUEST = 5,
        EXTENDED_RESPONSE,
        NAME_REQUEST,
        NAME_RESPONSE,
        DONE = 88
    };
    enum { EXTENDED_FEATURES_RESPONSE = 4, REMOTE_USER_TERMINATED = 0x13 };
    switch (connection->step) {
        case START:
            lmp_request_features(connection);
            connection->step = FEATURES;
            break;
        case FEATURES:
            if (opcode != LMP_FEATURES_RESPONSE)
                break;
            /* fall through */
        case EXTENDED_REQUEST:
            lmp_request_extended_features(connection);
            connection->step = EXTENDED_RESPONSE;
            break;
        case EXTENDED_RESPONSE:
            if (extended != EXTENDED_FEATURES_RESPONSE)
                break;
            /* fall through */
        case NAME_REQUEST:
            lmp_request_name(connection);
            connection->step = NAME_RESPONSE;
            break;
        case NAME_RESPONSE:
            if (opcode != LMP_NAME_RESPONSE || connection->remote_name)
                break;
            /* fall through */
        case DONE:
            lmp_detach(connection, REMOTE_USER_TERMINATED);
            connection->step = 0;
            break;
    }
}

int lmp_query_name(LmpConnection *connection, ReceivePacket *packet, const LmpRequest *request)
{
    (void)request;
    uint8_t opcode = 0, extended = 0, reason = 0;
    if (packet)
        lmp_decode(connection, packet, &opcode, &extended, &reason);
    BR23_ASSERT(!connection->stage);
    handle_name_reply(connection, opcode, extended);
    return 0;
}
