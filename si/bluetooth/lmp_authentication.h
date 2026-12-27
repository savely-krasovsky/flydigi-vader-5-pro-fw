#ifndef SI_LMP_AUTHENTICATION_H
#define SI_LMP_AUTHENTICATION_H

#include "bluetooth/lmp_cipher.h"
#include "sdk/classic.h"
#include <string.h>

enum { AUTHENTICATION_TIMEOUT_MS = 200 };

static inline void lmp_authenticate(LmpConnection *connection, uint8_t *address, uint8_t *random)
{
    LinkResponse result;
    classic_authenticate(address, random, connection->link_key, &result);
    memcpy(connection->cipher->response, result.response, sizeof result.response);
    memcpy(connection->cipher_offset, result.offset, sizeof result.offset);
}

#endif
