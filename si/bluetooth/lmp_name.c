#include "bluetooth/lmp_name.h"
#include "reconstruction/literals.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/commands.h"
#include "system/fault.h"

void lmp_request_name(LmpConnection *connection)
{
    lmp_request(connection, literals.opcode_reason, 2, 0);
}

int lmp_query_name(LmpConnection *connection, ReceivePacket *packet, const LmpRequest *request)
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
    (void)request;
    uint8_t opcode = 0, extended = 0, reason = 0;
    if (packet)
        lmp_decode(connection, packet, &opcode, &extended, &reason);
    if (connection->stage) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    switch (connection->step) {
        case START:
            lmp_request_features(connection);
            connection->step = FEATURES;
            break;
        case FEATURES:
            if (opcode != 80)
                break;
            /* fall through */
        case EXTENDED_REQUEST:
            lmp_request_extended_features(connection);
            connection->step = EXTENDED_RESPONSE;
            break;
        case EXTENDED_RESPONSE:
            if (extended != 4)
                break;
            /* fall through */
        case NAME_REQUEST:
            lmp_request_name(connection);
            connection->step = NAME_RESPONSE;
            break;
        case NAME_RESPONSE:
            if (opcode != 4 || connection->remote_name)
                break;
            /* fall through */
        case DONE:
            lmp_detach(connection, 0x13);
            connection->step = 0;
            break;
    }
    return 0;
}
