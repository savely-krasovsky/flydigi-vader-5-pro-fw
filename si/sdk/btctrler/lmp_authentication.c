#include "sdk/btctrler/lmp_authentication.h"
#include "include_lib/btctrler/hci_codes.h"
#include "sdk/btctrler/lmp_encryption_timer.h"
#include "sdk/btctrler/lmp_release.h"

void lmp_receive_response(LmpConnection *connection, const uint8_t *response)
{
    lmp_expect_response(connection);
    lmp_cancel_encryption_timer(connection);
    EncryptionState *cipher = connection->cipher;
    if (memcmp(cipher->response, response, sizeof cipher->response) != 0) {
        cipher->match = RESPONSE_INCORRECT;
        connection->error = HCI_AUTHENTICATION_FAILURE;
        lmp_authentication_complete(connection->handle, HCI_AUTHENTICATION_FAILURE);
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
    if (status == HCI_LMP_COLLISION) {
        connection->cipher->match = RESPONSE_CORRECT;
        status = 0;
    }
    lmp_authentication_complete(handle, status);
}
