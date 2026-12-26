#include "bluetooth/lmp_legacy.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_cipher.h"
#include "bluetooth/lmp_event.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/lmp_opcode.h"
#include "bluetooth/lmp_release.h"
#include "bluetooth/transport.h"
#include "sdk/classic.h"
#include "system/fault.h"
#include <string.h>

enum {
    AUTHENTICATED = 1 << 4,
    MUTUAL_AUTHENTICATION = 1 << 5,
    USE_LINK_KEY = 1,
    AUTHENTICATION_FAILURE = 5,
    KEY_MISSING = 6,
    PIN_REQUEST = 22,
};

const char lmp_block_fields[] = "1C016";

void lmp_combine(const uint8_t *a, const uint8_t *b, uint8_t *result)
{
    for (unsigned i = 0; i < 16; ++i)
        result[i] = a[i] ^ b[i];
}

static void authentication_complete(LmpConnection *connection, bool notify)
{
    connection->state |= AUTHENTICATED;
    lmp_authentication_complete(connection->handle, 0);
    connection->stage = LMP_LOCAL_ENCRYPTION;
    connection->step = WAIT_MODE_REQUEST;
    if (notify)
        lmp_key_notification(connection);
    lmp_cipher_close(connection);
}

void lmp_master_key(LmpConnection *connection, uint8_t opcode)
{
    switch (connection->step) {
        case SEND_CHALLENGE:
            lmp_cipher_open(connection);
            lmp_random(connection->cipher->random);
            lmp_request(connection, lmp_block_fields, LMP_AU_RAND, connection->cipher->random);
            lmp_expect_response(connection);
            connection->step = WAIT_RESPONSE;
            break;
        case WAIT_RESPONSE:
            if (opcode != LMP_SRES)
                break;
            if (connection->cipher->match == RESPONSE_INCORRECT) {
                lmp_connection_complete(connection->link, AUTHENTICATION_FAILURE,
                                        connection->handle, 1);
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
            authentication_complete(connection, false);
            break;
    }
}

static void pin_reply(LmpConnection *connection, const LmpRequest *request)
{
    if (request->opcode == 0x40e) {
        lmp_detach(connection, KEY_MISSING);
        return;
    }
    if (request->opcode != 0x40d)
        return;
    connection->cipher = lmp_malloc(sizeof *connection->cipher);
    if (!connection->cipher) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    uint8_t random[16];
    lmp_random(random);
    lmp_request(connection, lmp_block_fields, LMP_IN_RAND, random);
    classic_initialization_key(request->pin.data, random, request->pin.length,
                               connection->link->address, connection->cipher->initial);
    connection->step = WAIT_INITIAL_ACCEPTED;
}

static void send_combination(LmpConnection *connection)
{
    EncryptionState *cipher = connection->cipher;
    if (connection->encryption & USE_LINK_KEY)
        memcpy(cipher->initial, connection->link_key, sizeof cipher->initial);
    uint8_t random[16];
    lmp_random(random);
    classic_combination_key(hci_info.address, random, cipher->combination);
    lmp_combine(random, cipher->initial, cipher->peer);
    lmp_request(connection, lmp_block_fields, LMP_COMB_KEY, cipher->peer);
    connection->step = WAIT_COMBINATION;
}

void lmp_finish_combination(LmpConnection *connection, const uint8_t *packet)
{
    EncryptionState *cipher = connection->cipher;
    uint8_t random[16], combination[16];
    lmp_combine(packet, cipher->initial, random);
    classic_combination_key(connection->link->address, random, combination);
    lmp_combine(cipher->combination, combination, connection->link_key);
}

void lmp_master_pin(LmpConnection *connection, uint8_t opcode, uint8_t extended,
                    ReceivePacket *packet, const LmpRequest *request)
{
    switch (connection->step) {
        case REQUEST_PIN:
            lmp_emit_event(PIN_REQUEST, address_fields, connection->link->address);
            connection->step = WAIT_PIN_REPLY;
            break;
        case WAIT_PIN_REPLY:
            pin_reply(connection, request);
            break;
        case WAIT_INITIAL_ACCEPTED:
            if (extended != LMP_IN_RAND)
                break;
            if (opcode == LMP_REJECTED) {
                lmp_detach(connection, 19);
                break;
            }
            /* fall through */
        case SEND_COMBINATION:
            send_combination(connection);
            break;
        case WAIT_COMBINATION:
            if (opcode != LMP_COMB_KEY)
                break;
            lmp_random(connection->cipher->random);
            lmp_request(connection, lmp_block_fields, LMP_AU_RAND, connection->cipher->random);
            lmp_finish_combination(connection, packet->data + 1);
            lmp_expect_response(connection);
            connection->step = WAIT_RESPONSE;
            break;
        case WAIT_RESPONSE:
            if (opcode == LMP_SRES && connection->cipher->match != RESPONSE_INCORRECT)
                connection->step = WAIT_CHALLENGE;
            break;
        case WAIT_CHALLENGE:
            if (opcode == LMP_AU_RAND)
                authentication_complete(connection, true);
            break;
    }
}
