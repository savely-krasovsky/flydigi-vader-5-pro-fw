#include "sdk/btctrler/lmp_legacy.h"
#include "sdk/btctrler/capabilities.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_authentication.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_event.h"
#include "sdk/btctrler/lmp_machine.h"
#include "sdk/btctrler/lmp_opcode.h"
#include "sdk/btctrler/lmp_release.h"
#include "sdk/btctrler/lmp_slave_key.h"
#include "kernel/fault.h"
#include "sdk/classic.h"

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
                lmp_connection_complete(connection->link, HCI_AUTHENTICATION_FAILURE, handle,
                                        LINK_TYPE_ACL);
                lmp_detach(connection, HCI_AUTHENTICATION_FAILURE);
                break;
            }
            connection->step = WAIT_CHALLENGE;
            /* fall through */
        case WAIT_CHALLENGE:
            if (connection->encryption_status & MUTUAL_AUTHENTICATION) {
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
        default:
            break;
    }
}

void lmp_combine(const uint8_t *a, const uint8_t *b, uint8_t *result)
{
    for (unsigned i = 0; i < 16; ++i)
        result[i] = a[i] ^ b[i];
}

void lmp_slave_combination(LmpConnection *connection, const uint8_t *data)
{
    uint8_t peer_part[16], local_part[16];
    uint8_t peer_random[16], random[16];
    lmp_random(random);
    lmp_combine(random, connection->cipher->initial, connection->cipher->peer);
    lmp_response(connection, lmp_block_fields, LMP_COMB_KEY, connection->cipher->peer);
    lmp_combine(data, connection->cipher->initial, peer_random);
    function_E21(connection->link->address, peer_random, peer_part);
    function_E21(hci_info.address, random, local_part);
    lmp_combine(local_part, peer_part, connection->link_key);
}
