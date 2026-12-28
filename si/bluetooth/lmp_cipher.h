#ifndef SI_LMP_CIPHER_H
#define SI_LMP_CIPHER_H

#include "bluetooth/lmp.h"
#include <stddef.h>
#include <stdint.h>

enum {
    ENCRYPTION_MODE_REQUEST = 30,
    ACL_PAUSED = 2,
    ENCRYPTED = 4,
    MODE_REQUESTED = 32,
    RESUME_PENDING = 1u << 12,
};

enum { RESPONSE_CORRECT = 1, RESPONSE_INCORRECT = 2 };

typedef struct EncryptionState {
    uint8_t random[16], combination[16], peer[16], initial[16], response[4];
    uint8_t match;
} EncryptionState;

_Static_assert(sizeof(EncryptionState) == 69 && offsetof(EncryptionState, response) == 64,
               "BR/EDR authentication state");

void lmp_random(uint8_t output[16]);
void lmp_cipher_open(LmpConnection *connection);
void lmp_initial_random(LmpConnection *connection, const uint8_t *random);
void lmp_respond_to_challenge(LmpConnection *connection, uint8_t *random);
void lmp_receive_challenge(LmpConnection *connection, const uint8_t *random);
void lmp_receive_response(LmpConnection *connection, const uint8_t *response);
void lmp_challenge_rejected(LmpConnection *connection, unsigned reason);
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
