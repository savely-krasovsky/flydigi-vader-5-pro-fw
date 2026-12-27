#include "bluetooth/lmp_authentication.h"
#include "bluetooth/lmp_encryption_timer.h"
#include "bluetooth/lmp_release.h"

enum { AUTHENTICATION_FAILURE = 5, TRANSACTION_COLLISION = 35 };

inline void lmp_expect_response(LmpConnection *connection)
{
    lmp_authenticate(connection, connection->link->address, connection->cipher->random);
}

void lmp_receive_response(LmpConnection *connection, const uint8_t *response)
{
    lmp_expect_response(connection);
    lmp_cancel_encryption_timer(connection);
    EncryptionState *cipher = connection->cipher;
    if (memcmp(cipher->response, response, sizeof cipher->response)) {
        cipher->match = RESPONSE_INCORRECT;
        connection->error = AUTHENTICATION_FAILURE;
        lmp_authentication_complete(connection->handle, AUTHENTICATION_FAILURE);
    } else {
        connection->encryption_timer =
            timer_once(connection, lmp_encryption_timeout, AUTHENTICATION_TIMEOUT_MS);
        connection->cipher->match = RESPONSE_CORRECT;
    }
}

void lmp_challenge_rejected(LmpConnection *connection, unsigned reason)
{
    unsigned status = reason & 0xff;
    unsigned handle = connection->handle;
    if (status == TRANSACTION_COLLISION) {
        connection->cipher->match = RESPONSE_CORRECT;
        status = 0;
    }
    lmp_authentication_complete(handle, status);
}
