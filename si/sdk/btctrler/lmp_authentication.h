#ifndef SI_LMP_AUTHENTICATION_H
#define SI_LMP_AUTHENTICATION_H

#include "sdk/btctrler/lmp.h"
#include "sdk/btctrler/lmp_cipher.h"
#include "sdk/btctrler/lmp_release.h"
#include "kernel/fault.h"
#include "sdk/classic.h"
#include <string.h>

enum { AUTHENTICATION_TIMEOUT_MS = 200 };

static inline EncryptionState *lmp_prepare_cipher(LmpConnection *connection)
{
    if (connection->cipher)
        return connection->cipher;
    connection->cipher = lmp_malloc(sizeof *connection->cipher);
    if (!connection->cipher) {
        cpu_assert_debug();
        for (;;) {
        }
    }
    return connection->cipher;
}

static inline void lmp_authenticated(LmpConnection *connection)
{
    connection->state |= AUTHENTICATED;
    lmp_authentication_complete(connection->handle, 0);
}

static inline void lmp_store_response(LmpConnection *connection, const LinkResponse *result)
{
    memcpy(connection->cipher->response, result->response, sizeof result->response);
    memcpy(connection->cipher_offset, result->offset, sizeof result->offset);
}

static inline void lmp_authenticate(LmpConnection *connection, uint8_t *address, uint8_t *random)
{
    LinkResponse result;
    classic_authenticate(address, random, connection->link_key, &result);
    lmp_store_response(connection, &result);
}

static inline void lmp_expect_response(LmpConnection *connection)
{
    lmp_authenticate(connection, connection->link->address, connection->cipher->random);
}

void lmp_receive_response(LmpConnection *connection, const uint8_t *response);
void lmp_challenge_rejected(LmpConnection *connection, unsigned reason);

#endif
