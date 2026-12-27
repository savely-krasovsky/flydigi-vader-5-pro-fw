#include "bluetooth/lmp_authentication.h"
#include "bluetooth/lmp_encryption_timer.h"
#include "bluetooth/capabilities.h"
#include "bluetooth/commands.h"
#include "bluetooth/exchange.h"
#include "bluetooth/format.h"
#include "bluetooth/lmp_machine.h"
#include "bluetooth/transport.h"
#include "system/fault.h"

enum { SRES = 24, CHALLENGE_RECEIVED = 128 };

static const char response_fields[] = "1C004";

void lmp_initial_random(LmpConnection *connection, const uint8_t *random)
{
    lmp_cipher_open(connection);
    memcpy(connection->cipher->random, random, 16);
}

void lmp_cipher_open(LmpConnection *connection)
{
    if (connection->cipher)
        return;
    connection->cipher = lmp_malloc(sizeof *connection->cipher);
    if (!connection->cipher) {
        cpu_assert_debug();
        for (;;) {
        }
    }
}

void lmp_respond_to_challenge(LmpConnection *connection, uint8_t *random)
{
    lmp_cancel_encryption_timer(connection);
    connection->encryption_timer =
        timer_once(connection, lmp_encryption_timeout, AUTHENTICATION_TIMEOUT_MS);
    lmp_authenticate(connection, hci_info.address, random);
    lmp_response(connection, response_fields, SRES, connection->cipher->response);
}

void lmp_receive_challenge(LmpConnection *connection, const uint8_t *random)
{
    lmp_initial_random(connection, random);
    connection->encryption_status |= CHALLENGE_RECEIVED;
    if (connection->stage || connection->step != WAIT_AUTHENTICATION)
        lmp_respond_to_challenge(connection, connection->cipher->random);
}
