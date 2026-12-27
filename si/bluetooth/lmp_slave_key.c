#include "bluetooth/lmp_encryption.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_opcode.h"
#include "reconstruction/catalog.h"
#include <string.h>

enum { HCI_LINK_KEY_REPLY = 0x040b, HCI_LINK_KEY_NEGATIVE_REPLY = 0x040c };
enum { NOTIFY_KEY = 1 << 1, LOCAL_CHALLENGE = 1 << 10, KEY_MISSING = 6 };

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
                    lmp_request(connection, catalog.lmp_block_fields, LMP_AU_RAND, random);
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
                lmp_response(connection, catalog.literals.ll_vendor_fields, LMP_REJECTED,
                             LMP_AU_RAND >> 1, KEY_MISSING);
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
    }
    return 0;
}
