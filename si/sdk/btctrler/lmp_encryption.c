#include "sdk/btctrler/lmp_encryption.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_encryption_timer.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "kernel/fault.h"

void lmp_start_encryption(LmpConnection *connection)
{
    uint8_t random[16];
    lmp_random(random);
    lmp_set_frame_key(connection, random);
    if (connection->encryption & MODE_REQUESTED)
        lmp_response(connection, lmp_start_fields, ENCRYPT_RX, LMP_START_ENCRYPTION, random);
    else
        lmp_request(connection, lmp_start_fields, ENCRYPT_RX, LMP_START_ENCRYPTION, random);
}

int lmp_master_encrypt(LmpConnection *connection, enum LmpOpcode opcode, unsigned extended,
                       const uint32_t *command)
{
    enum { KEY_SIZE = 16, SWITCH_HANDLER = 2 };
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
            if (connection->encryption & MODE_REQUESTED)
                lmp_response(connection, "11", LMP_KEY_SIZE_REQUEST, KEY_SIZE);
            else
                lmp_request(connection, "11", LMP_KEY_SIZE_REQUEST, KEY_SIZE);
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
        default:
            break;
    }
    return 0;
}
