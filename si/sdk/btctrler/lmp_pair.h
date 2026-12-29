#ifndef SI_LMP_PAIR_H
#define SI_LMP_PAIR_H

#include "sdk/btctrler/lmp.h"

enum PairingProtocol {
    PAIR_CONFIRM = 0,
    PAIR_OOB = 1,
    PAIR_PASSKEY = 2,
};

enum PairingAction {
    PAIR_REJECT,
    PAIR_CHECK,
    PAIR_NEXT_ROUND,
    PAIR_ASK_USER,
};

enum { PASSKEY_ROUNDS = 20 };

/* The byte that a round commits to: a marker with one bit of the passkey. */
static inline uint8_t passkey_round(uint32_t passkey, uint8_t bit)
{
    enum { ROUND_MARKER = 0x80 };
    return passkey & (1u << bit) ? ROUND_MARKER | 1 : ROUND_MARKER;
}

void lmp_local_check(LmpConnection *connection, uint8_t output[16]);
void lmp_accept_check(LmpConnection *connection);
bool lmp_verify_check(LmpConnection *connection, const uint8_t *payload);
void lmp_request_check(LmpConnection *connection);
enum PairingAction lmp_verify_number(LmpConnection *connection);
void lmp_select_protocol(struct PairingState *pairing);
void lmp_prepare_public_key(LmpConnection *connection);
void lmp_receive_public_key(LmpConnection *connection, const uint8_t *payload);

#endif
