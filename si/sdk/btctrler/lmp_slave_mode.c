#include "sdk/btctrler/lmp_slave_mode.h"
#include "sdk/btctrler/lmp_encryption.h"
#include "sdk/btctrler/lmp_master.h"
#include "sdk/btctrler/lmp_opcode.h"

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
        default:
            break;
    }
    return 0;
}
