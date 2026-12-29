#include "sdk/btctrler/lmp_slave_key.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/link_control.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_encryption.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_legacy.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/lmp_reply.h"
#include <string.h>

void lmp_cipher_close(LmpConnection *connection)
{
    if (connection->cipher) {
        lmp_free(connection->cipher);
        connection->cipher = NULL;
    }
}

int lmp_slave_key(LmpConnection *connection, uint8_t opcode, const uint32_t *command)
{
    switch (connection->step) {
        case REQUEST_LINK_KEY:
            lmp_key_request(connection->link);
            connection->step = WAIT_LINK_KEY;
            break;
        case WAIT_LINK_KEY:
            if (*command == HCI_LINK_KEY_REPLY) {
                memcpy(connection->link_key, lmp_host_request(command)->key,
                       sizeof connection->link_key);
                if (connection->encryption_status & LOCAL_CHALLENGE) {
                    uint8_t random[16];
                    lmp_random(random);
                    lmp_request(connection, lmp_block_fields, LMP_AU_RAND, random);
                    connection->step = WAIT_RESPONSE;
                    break;
                }
                if (connection->encryption_status & NOTIFY_KEY)
                    lmp_key_notification(connection);
                connection->transaction = !connection->role;
                lmp_respond_to_challenge(connection, connection->cipher->random);
                lmp_wait_mode(connection);
                lmp_cipher_close(connection);
                return 1;
            } else if (*command == HCI_LINK_KEY_NEGATIVE_REPLY) {
                lmp_reject(connection, LMP_AU_RAND, HCI_KEY_MISSING);
                connection->step = WAIT_AUTHENTICATION;
                connection->stage = LMP_CONNECT;
            }
            break;
        case WAIT_RESPONSE:
            if (opcode == LMP_SRES) {
                if (connection->cipher->match == RESPONSE_CORRECT)
                    lmp_wait_mode(connection);
                lmp_cipher_close(connection);
            }
            break;
        default:
            break;
    }
    return 0;
}
