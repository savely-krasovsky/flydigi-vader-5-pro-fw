#ifndef SI_LMP_AUTHENTICATION_H
#define SI_LMP_AUTHENTICATION_H

#include "bluetooth/lmp_cipher.h"
#include "system/fault.h"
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

static inline void lmp_authenticate(LmpConnection *connection, uint8_t *address, uint8_t *random)
{
    LinkResponse result;
    classic_authenticate(address, random, connection->link_key, &result);
    memcpy(connection->cipher->response, result.response, sizeof result.response);
    memcpy(connection->cipher_offset, result.offset, sizeof result.offset);
}

static inline void lmp_expect_response(LmpConnection *connection)
{
    lmp_authenticate(connection, connection->link->address, connection->cipher->random);
}

#endif
