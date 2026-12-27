#include "bluetooth/lmp_encryption.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_encryption_timer.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/transport.h"
#include "reconstruction/literals.h"
#include "system/fault.h"

int lmp_master_encrypt(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                       const LmpRequest *request)
{
    enum { REMOTE_REQUEST = 32, KEY_SIZE = 16, SWITCH_HANDLER = 2 };
    switch (connection->step) {
        case WAIT_MODE_REQUEST:
            if (opcode == LMP_ENCRYPTION_MODE_REQUEST) {
                cpu_assert_debug();
                for (;;) {
                }
            }
            if (request->opcode != 0x413)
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

int lmp_slave_encrypt(LmpConnection *connection, uint8_t opcode, uint8_t extended)
{
    switch (connection->step) {
        case WAIT_MODE_REQUEST:
            if (opcode != LMP_ENCRYPTION_MODE_REQUEST)
                break;
            if (!connection->role) {
                connection->stage = LMP_LOCAL_ENCRYPTION;
                connection->step = SEND_KEY_SIZE;
                lmp_set_handler(connection, lmp_master);
                return 2;
            }
            connection->step = WAIT_KEY_SIZE_REQUEST;
            break;
        case WAIT_ENCRYPTION_MODE:
            if (opcode != LMP_REJECTED && extended == LMP_ENCRYPTION_MODE_REQUEST)
                connection->step = WAIT_KEY_SIZE_REQUEST;
            break;
        case WAIT_KEY_SIZE_REQUEST:
            if (opcode == LMP_KEY_SIZE_REQUEST)
                connection->step = WAIT_START_ENCRYPTION;
            break;
        case WAIT_START_ENCRYPTION:
            if (opcode == LMP_START_ENCRYPTION)
                lmp_slave_encryption_enabled(connection);
            break;
    }
    return 0;
}
