#ifndef SI_LMP_CIPHER_H
#define SI_LMP_CIPHER_H

#include "sdk/btctrler/lmp.h"
#include <stddef.h>
#include <stdint.h>

/* Bits of LmpConnection.encryption_status. The low octet is also the field
 * encryption. */
enum {
    USE_LINK_KEY = 1 << 0,
    NOTIFY_KEY = 1 << 1,
    ENCRYPTED = 1 << 2,
    MODE_REQUESTED = 1 << 5,
    RESTART_AFTER_SWITCH = 1 << 6,
    CHALLENGE_RECEIVED = 1 << 7,
    AUTHENTICATE_ON_CONNECT = 1 << 8,
    LOCAL_CHALLENGE = 1 << 10,
    RESUME_PENDING = 1 << 12,
    MUTUAL_AUTHENTICATION = 1 << 13,
};

enum { RESPONSE_CORRECT = 1, RESPONSE_INCORRECT = 2 };

typedef struct EncryptionState {
    uint8_t random[16], combination[16], peer[16], initial[16], response[4];
    uint8_t match;
} EncryptionState;

_Static_assert(sizeof(EncryptionState) == 69 && offsetof(EncryptionState, response) == 64,
               "BR/EDR authentication state");

/* Fields of LMP_start_encryption_req, which switches encryption in one direction. */
extern const char lmp_start_fields[];

void lmp_random(uint8_t output[16]);
void lmp_cipher_open(LmpConnection *connection);
void lmp_initial_random(LmpConnection *connection, const uint8_t *random);
void lmp_respond_to_challenge(LmpConnection *connection, uint8_t *random);
void lmp_receive_challenge(LmpConnection *connection, const uint8_t *random);
void lmp_receive_mode(LmpConnection *connection);
void lmp_receive_size(LmpConnection *connection, uint8_t size);
void lmp_start_accepted(LmpConnection *connection);
void lmp_stop_accepted(LmpConnection *connection);
void lmp_receive_start(LmpConnection *connection, uint8_t *random);
void lmp_receive_stop(LmpConnection *connection);
void lmp_receive_pause(LmpConnection *connection);
void lmp_receive_resume(LmpConnection *connection);
void lmp_receive_capability(LmpConnection *connection, const uint8_t *io);

#endif
