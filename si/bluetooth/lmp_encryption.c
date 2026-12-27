#include "bluetooth/lmp_encryption.h"
#include "bluetooth/link_control.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_encryption_timer.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/transport.h"
#include "reconstruction/literals.h"
#include "system/fault.h"

void lmp_start_encryption(LmpConnection *connection)
{
    uint8_t random[16];
    lmp_random(random);
    lmp_set_frame_key(connection, random);
    if (connection->encryption & MODE_REQUESTED)
        lmp_response(connection, lmp_start_fields, 2, LMP_START_ENCRYPTION, random);
    else
        lmp_request(connection, lmp_start_fields, 2, LMP_START_ENCRYPTION, random);
}

int lmp_master_encrypt(LmpConnection *connection, enum LmpOpcode opcode, unsigned extended,
                       const uint32_t *command)
{
    enum { REMOTE_REQUEST = 32, KEY_SIZE = 16, SWITCH_HANDLER = 2 };
    switch (connection->step) {
        case WAIT_MODE_REQUEST:
            if (opcode == LMP_ENCRYPTION_MODE_REQUEST) {
                cpu_assert_debug();
                for (;;) {
                }
            }
            if (*command != HCI_SET_CONNECTION_ENCRYPTION)
                break;
            /* fall through */
        case SEND_ENCRYPTION_MODE:
            lmp_request_encryption(connection);
            connection->step = WAIT_ENCRYPTION_MODE;
            break;
        case WAIT_ENCRYPTION_MODE:
            if (extended != LMP_ENCRYPTION_MODE_REQUEST)
                break;
            if (connection->role == 1) {
                connection->stage = LMP_REMOTE_ENCRYPTION;
                connection->step = WAIT_KEY_SIZE_REQUEST;
                lmp_set_handler(connection, lmp_slave);
                return SWITCH_HANDLER;
            }
            /* fall through */
        case SEND_KEY_SIZE:
            connection->key_size = KEY_SIZE;
            if (connection->encryption & REMOTE_REQUEST)
                lmp_response(connection, literals.opcode_reason, LMP_KEY_SIZE_REQUEST, KEY_SIZE);
            else
                lmp_request(connection, literals.opcode_reason, LMP_KEY_SIZE_REQUEST, KEY_SIZE);
            connection->step = WAIT_KEY_SIZE;
            break;
        case WAIT_KEY_SIZE:
            if (opcode != LMP_KEY_SIZE_REQUEST &&
                (opcode == LMP_REJECTED || extended != LMP_KEY_SIZE_REQUEST))
                break;
            /* fall through */
        case SEND_START_ENCRYPTION:
            lmp_start_encryption(connection);
            connection->step = WAIT_START_ACCEPTED;
            break;
        case WAIT_START_ACCEPTED:
            if (opcode != LMP_REJECTED && extended == LMP_START_ENCRYPTION)
                lmp_finish_switch(connection, true);
            break;
    }
    return 0;
}
