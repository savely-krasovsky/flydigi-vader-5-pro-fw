#include "bluetooth/lmp_legacy.h"
#include "bluetooth/lmp_authentication.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_release.h"
#include "system/fault.h"

enum { MUTUAL_AUTHENTICATION = 1 << 5, AUTHENTICATION_FAILURE = 5 };

const char lmp_block_fields[] = "1C016";

void lmp_master_key(LmpConnection *connection, uint8_t opcode)
{
    switch (connection->step) {
        case SEND_CHALLENGE:
            lmp_random(lmp_prepare_cipher(connection)->random);
            lmp_request(connection, lmp_block_fields, LMP_AU_RAND, connection->cipher->random);
            lmp_expect_response(connection);
            connection->step = WAIT_RESPONSE;
            break;
        case WAIT_RESPONSE:
            if (opcode != LMP_SRES)
                break;
            if (connection->cipher->match == RESPONSE_INCORRECT) {
                unsigned handle = connection->handle;
                lmp_connection_complete(connection->link, AUTHENTICATION_FAILURE, handle, 1);
                lmp_detach(connection, AUTHENTICATION_FAILURE);
                break;
            }
            connection->step = WAIT_CHALLENGE;
            /* fall through */
        case WAIT_CHALLENGE:
            if (connection->encryption_flags & MUTUAL_AUTHENTICATION) {
                if (opcode != LMP_AU_RAND)
                    break;
                lmp_key_notification(connection);
            } else {
                if (opcode != LMP_SRES)
                    break;
                if (connection->cipher->match != RESPONSE_CORRECT) {
                    cpu_assert_debug();
                    for (;;) {
                    }
                }
            }
            lmp_authenticated(connection);
            connection->stage = LMP_LOCAL_ENCRYPTION;
            connection->step = WAIT_MODE_REQUEST;
            lmp_cipher_close(connection);
            break;
    }
}
